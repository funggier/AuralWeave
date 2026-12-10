using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using AuralWeave.Core;

namespace AuralWeave.Audio.Windows;

public static class NativeApplicationAudioCatalog
{
    private const int SampleRate = 48000;
    private const int Channels = 2;

    public static IReadOnlyList<AudioEndpoint> Applications()
    {
        var audioProcesses = ActiveAudioProcesses();
        var windowed = new List<(string Executable, AudioEndpoint Source)>();
        var background = new List<(string Executable, AudioEndpoint Source)>();
        foreach (var process in Process.GetProcesses())
        {
            using (process)
            {
                if (process.Id == Environment.ProcessId) continue;
                try
                {
                    var hasWindow = process.MainWindowHandle != IntPtr.Zero;
                    if (!hasWindow && !audioProcesses.Contains(process.Id)) continue;

                    var executable = process.ProcessName;
                    var title = hasWindow ? process.MainWindowTitle.Trim() : "";
                    var label = title.Length == 0 ? executable : $"{executable} ({title})";
                    var started = process.StartTime.ToFileTimeUtc();
                    var id = FormattableString.Invariant($"application:{process.Id}:{started}");
                    var source = new AudioEndpoint(id, label, AudioEndpointKind.Application,
                        SampleRate: SampleRate, Channels: Channels);
                    (hasWindow ? windowed : background).Add((executable, source));
                }
                catch (Exception ex) when (ex is Win32Exception or InvalidOperationException or NotSupportedException)
                {
                    // A process can exit or become inaccessible during enumeration.
                }
            }
        }

        // Browsers and Electron apps often play through a windowless helper with
        // the same executable name. The visible app captures its process tree.
        var visibleNames = windowed.Select(x => x.Executable).ToHashSet(StringComparer.OrdinalIgnoreCase);
        return windowed.Concat(background.Where(x => !visibleNames.Contains(x.Executable)))
            .Select(x => x.Source)
            .OrderBy(x => x.Name, StringComparer.CurrentCultureIgnoreCase)
            .ThenBy(x => x.Id, StringComparer.Ordinal)
            .ToArray();
    }

    private static HashSet<int> ActiveAudioProcesses()
    {
        var ids = new int[64];
        var count = NativeAudioSessionProcesses(ids, ids.Length);
        if (count > ids.Length)
        {
            ids = new int[count];
            count = NativeAudioSessionProcesses(ids, ids.Length);
        }
        return ids.Take(Math.Clamp(count, 0, ids.Length)).ToHashSet();
    }

    [DllImport("AuralWeave.Native", EntryPoint = "aw_audio_session_processes",
        CallingConvention = CallingConvention.Cdecl)]
    private static extern int NativeAudioSessionProcesses([Out] int[] processIds, int capacity);
}
