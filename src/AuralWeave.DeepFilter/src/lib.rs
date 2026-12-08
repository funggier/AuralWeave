use df::tract::{DfParams, DfTract, RuntimeParams};
use ndarray::{ArrayView2, ArrayViewMut2};
use std::panic::catch_unwind;
use std::ptr;
use std::sync::{mpsc, OnceLock};
use std::thread;

const FRAME_LENGTH: usize = 480;
const INTERNAL_RATE: usize = 48_000;
type Frame = [f32; 2 * FRAME_LENGTH];

pub struct DeepFilter {
    channels: usize,
    delay_frames: u32,
    input: mpsc::SyncSender<Frame>,
    output: mpsc::Receiver<Frame>,
    worker: thread::JoinHandle<()>,
}

static MODEL_DATA: OnceLock<DfParams> = OnceLock::new();
static LOW_LATENCY_MODEL_DATA: OnceLock<DfParams> = OnceLock::new();

fn model_params(model: u32) -> Option<DfParams> {
    match model {
        0 => Some(MODEL_DATA.get_or_init(DfParams::default).clone()),
        1 => {
            if let Some(weights) = LOW_LATENCY_MODEL_DATA.get() {
                return Some(weights.clone());
            }
            let path = std::env::current_exe().ok()?;
            let archive = path.parent()?.join("models").join("deepfilter")
                .join("DeepFilterNet3_ll_onnx.tar.gz");
            let weights = DfParams::new(archive).ok()?;
            Some(LOW_LATENCY_MODEL_DATA.get_or_init(|| weights).clone())
        }
        _ => None,
    }
}

fn create(channels: usize, attenuation_db: f32, model: u32) -> Option<DeepFilter> {
    if !(1..=2).contains(&channels) || !(0.0..=100.0).contains(&attenuation_db) {
        return None;
    }

    let (input, incoming) = mpsc::sync_channel::<Frame>(1);
    let (outgoing, output) = mpsc::sync_channel(1);
    let (ready, metadata) = mpsc::sync_channel(1);
    // Tract's recurrent state uses Rc and must stay on its originating thread.
    // Bounded channels carry fixed-size PCM frames without sharing that state.
    let worker = thread::Builder::new()
        .name("AuralWeave DeepFilterNet3".into())
        .spawn(move || {
            let Some(weights) = model_params(model) else { return };
            let params = RuntimeParams::default_with_ch(channels)
                .with_atten_lim(attenuation_db.max(0.01))
                .with_thresholds(-15.0, 35.0, 35.0);
            let Ok(mut model) = DfTract::new(weights, &params) else { return };
            if model.sr != INTERNAL_RATE || model.hop_size != FRAME_LENGTH {
                return;
            }
            let delay = model.fft_size - model.hop_size + model.lookahead * model.hop_size;
            if ready.send(delay as u32).is_err() {
                return;
            }

            let shape = (channels, FRAME_LENGTH);
            let samples = channels * FRAME_LENGTH;
            while let Ok(frame) = incoming.recv() {
                let mut result = [0.0; 2 * FRAME_LENGTH];
                let input = ArrayView2::from_shape(shape, &frame[..samples]).unwrap();
                let output = ArrayViewMut2::from_shape(shape, &mut result[..samples]).unwrap();
                if model.process(input, output).is_err() || outgoing.send(result).is_err() {
                    return;
                }
            }
        })
        .ok()?;

    let delay_frames = metadata.recv().ok()?;
    Some(DeepFilter { channels, delay_frames, input, output, worker })
}

#[no_mangle]
pub extern "C" fn aw_df_create(channels: u32, attenuation_db: f32) -> *mut DeepFilter {
    aw_df_create_model(channels, attenuation_db, 0)
}

#[no_mangle]
pub extern "C" fn aw_df_create_model(
    channels: u32,
    attenuation_db: f32,
    model: u32,
) -> *mut DeepFilter {
    match catch_unwind(|| create(channels as usize, attenuation_db, model)) {
        Ok(Some(state)) => Box::into_raw(Box::new(state)),
        _ => ptr::null_mut(),
    }
}

/// The caller supplies separate planar buffers of channels * 480 floats.
#[no_mangle]
pub unsafe extern "C" fn aw_df_process(
    state: *mut DeepFilter,
    input: *const f32,
    output: *mut f32,
) -> i32 {
    let Some(state) = state.as_mut() else { return 0 };
    if input.is_null() || output.is_null() {
        return 0;
    }
    let samples = state.channels * FRAME_LENGTH;
    let mut frame = [0.0; 2 * FRAME_LENGTH];
    frame[..samples].copy_from_slice(std::slice::from_raw_parts(input, samples));
    if state.input.send(frame).is_err() {
        return 0;
    }
    let Ok(result) = state.output.recv() else { return 0 };
    ptr::copy_nonoverlapping(result.as_ptr(), output, samples);
    1
}

#[no_mangle]
pub unsafe extern "C" fn aw_df_destroy(state: *mut DeepFilter) {
    if !state.is_null() {
        let DeepFilter { input, worker, .. } = *Box::from_raw(state);
        drop(input);
        let _ = worker.join();
    }
}

#[no_mangle]
pub unsafe extern "C" fn aw_df_delay_frames(state: *const DeepFilter) -> u32 {
    state.as_ref().map_or(0, |state| state.delay_frames)
}
