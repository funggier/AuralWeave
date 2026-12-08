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
        var row = new Grid { Margin = new Thickness(8, 9, 8, 0) };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(166) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        row.Children.Add(new TextBlock { Text = "Resampling", VerticalAlignment = VerticalAlignment.Center });
        var picker = new ComboBox
        {
            ItemsSource = choices,
            SelectedItem = choices.First(choice => choice.Key == quality),
            DisplayMemberPath = "Value",
            ToolTip = "The model runs at 48 kHz. This setting controls conversion at other device rates."
        };
        Grid.SetColumn(picker, 1);
        row.Children.Add(picker);
        panel.Children.Add(row);
        picker.SelectionChanged += (_, _) =>
        {
            if (!_refreshingFilters && picker.SelectedItem is KeyValuePair<RnnoiseResamplingQuality, string> choice)
                change(choice.Key);
        };
    }

    private void BuildDeepFilterNetSettings(Panel panel, FilterStage filter)
    {
        var settings = filter.DeepFilterNet ?? DeepFilterNetSettings.Default;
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
        panel.Children.Add(MutedText("DeepFilterNet3 · 48 kHz · about 40 ms filter delay\n" +
            "0 dB bypasses the filter. High-band mix restores original audio above 24 kHz at source rates above 48 kHz."));
    }
}
