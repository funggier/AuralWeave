using System.Windows;
using System.Windows.Controls;
using AuralWeave.Core;

namespace AuralWeave.Desktop;

public partial class MainWindow
{
    private void BuildDenoiserResampling(Panel panel, RnnoiseResamplingQuality quality,
                                         Action<RnnoiseResamplingQuality> change)
    {
        KeyValuePair<RnnoiseResamplingQuality, string>[] choices =
        [
            new(RnnoiseResamplingQuality.LegacyLinear, "Fast / Legacy (Linear)"),
            new(RnnoiseResamplingQuality.Balanced, "Balanced (32-tap FIR)"),
            new(RnnoiseResamplingQuality.HighQuality, "High Quality (64-tap FIR) · Default"),
            new(RnnoiseResamplingQuality.MaximumQuality, "Maximum Quality (96-tap FIR)")
        ];
        BuildDenoiserPicker(panel, "Resampling",
            "The model runs at 48 kHz. This setting controls conversion at other device rates.",
            choices, quality, change);
    }

    private void BuildDenoiserChannels(Panel panel, FilterStage filter) =>
        BuildDenoiserPicker(panel, "Channels", "Mono averages left and right before denoising and sends the result to both output channels.",
            [new(false, "Stereo"), new(true, "Mono (Mix L/R)")], filter.MixToMono, mono =>
                QueueFilterSettings(filter.Id, stage => stage with { MixToMono = mono }));

    private void BuildDenoiserPicker<T>(Panel panel, string label, string tooltip,
        KeyValuePair<T, string>[] choices, T selected, Action<T> change)
    {
        var row = new Grid { Margin = new Thickness(8, 9, 8, 0) };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(166) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        row.Children.Add(new TextBlock { Text = label, VerticalAlignment = VerticalAlignment.Center });
        var picker = new ComboBox
        {
            ItemsSource = choices,
            SelectedItem = choices.First(choice => EqualityComparer<T>.Default.Equals(choice.Key, selected)),
            DisplayMemberPath = "Value",
            ToolTip = tooltip
        };
        Grid.SetColumn(picker, 1);
        row.Children.Add(picker);
        panel.Children.Add(row);
        picker.SelectionChanged += (_, _) =>
        {
            if (!_refreshingFilters && picker.SelectedItem is KeyValuePair<T, string> choice)
                change(choice.Key);
        };
    }

    private void BuildDeepFilterNetSettings(Panel panel, FilterStage filter)
    {
        var settings = filter.DeepFilterNet ?? DeepFilterNetSettings.Default;
        var delay = MutedText(DeepFilterNetDelayText(settings.Model));
        BuildDenoiserPicker(panel, "Model", "Select the standard or low-latency 48 kHz model.",
            [new(DeepFilterNetModel.Standard, "DeepFilterNet3"),
             new(DeepFilterNetModel.LowLatency, "DeepFilterNet3 Low (Low Latency)")],
            settings.Model, model =>
            {
                QueueFilterSettings(filter.Id, stage => stage with
                {
                    DeepFilterNet = (stage.DeepFilterNet ?? DeepFilterNetSettings.Default) with { Model = model }
                });
                delay.Text = DeepFilterNetDelayText(model);
            });
        BuildDenoiserChannels(panel, filter);
        panel.Children.Add(MakeFilterSlider("Attenuation limit", filter.Parameter, 0, 100, 0.5, "dB",
            value => QueueFilterSettings(filter.Id, stage => stage with { Parameter = value })));
        BuildDenoiserResampling(panel, settings.ResamplingQuality, quality =>
            QueueFilterSettings(filter.Id, stage => stage with
            {
                DeepFilterNet = (stage.DeepFilterNet ?? DeepFilterNetSettings.Default) with
                { ResamplingQuality = quality }
            }));
        panel.Children.Add(MakeFilterSlider("High-band mix", settings.HighBandPercent, 0, 100, 0.1, "%",
            value => QueueFilterSettings(filter.Id, stage => stage with
            {
                DeepFilterNet = (stage.DeepFilterNet ?? DeepFilterNetSettings.Default) with
                { HighBandPercent = value }
            })));
        panel.Children.Add(delay);
        panel.Children.Add(MutedText(
            "0 dB bypasses the filter. High-band mix restores original audio above 24 kHz at source rates above 48 kHz."));
    }

    private static string DeepFilterNetDelayText(DeepFilterNetModel model) =>
        $"48 kHz · about {(model == DeepFilterNetModel.LowLatency ? 20 : 40)} ms filter delay";
}
