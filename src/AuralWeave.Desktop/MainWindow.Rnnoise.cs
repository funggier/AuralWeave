using System.IO;
using System.Windows;
using System.Windows.Controls;
using AuralWeave.Audio.Windows;
using AuralWeave.Core;
using Microsoft.Win32;

namespace AuralWeave.Desktop;

public partial class MainWindow
{
    private readonly RnnoiseModelCatalog _rnnoiseModels = RnnoiseModelCatalog.Portable();

    private void BuildRnnoiseSettings(Panel panel, FilterStage filter)
    {
        var choices = _rnnoiseModels.List().ToList();
        var selected = choices.FirstOrDefault(m => m.Id == filter.RnnoiseModelId);
        if (selected is null)
        {
            // Never silently substitute Standard when a preset's model is gone.
            selected = new RnnoiseModelInfo(filter.RnnoiseModelId,
                $"Missing module: {filter.RnnoiseModelId}",
                "Install the missing model again, or choose Standard.", null);
            choices.Add(selected);
        }

        var row = new Grid { Margin = new Thickness(8, 9, 8, 0) };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(166) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        row.Children.Add(new TextBlock
        {
            Text = "RNNoise model",
            VerticalAlignment = VerticalAlignment.Center
        });
        var picker = new ComboBox
        {
            ItemsSource = choices,
            SelectedItem = selected,
            DisplayMemberPath = nameof(RnnoiseModelInfo.DisplayName),
            ToolTip = "Each RNNoise card chooses its own model module"
        };
        Grid.SetColumn(picker, 1);
        row.Children.Add(picker);
        panel.Children.Add(row);

        picker.SelectionChanged += (_, _) =>
        {
            if (_refreshingFilters || picker.SelectedItem is not RnnoiseModelInfo picked) return;
            QueueFilterSettings(filter.Id, stage => stage with
            {
                RnnoiseModelId = picked.Id
            });
            // Refresh description, missing-state hint and removal availability.
            RefreshFilterRows();
        };

        // RNNoise always operates internally at 48 kHz. These choices
        // affect only its input/output sample-rate conversion.
        var qualityChoices = new List<KeyValuePair<RnnoiseResamplingQuality, string>>
        {
            new(RnnoiseResamplingQuality.LegacyLinear, "Fast / Legacy (Linear)"),
            new(RnnoiseResamplingQuality.Balanced, "Balanced (32-tap FIR)"),
            new(RnnoiseResamplingQuality.HighQuality, "High Quality (64-tap FIR) · Default"),
            new(RnnoiseResamplingQuality.MaximumQuality, "Maximum Quality (96-tap FIR)")
        };
        var qualityRow = new Grid { Margin = new Thickness(8, 9, 8, 0) };
        qualityRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(166) });
        qualityRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        qualityRow.Children.Add(new TextBlock
        {
            Text = "Resampling",
            VerticalAlignment = VerticalAlignment.Center
        });
        var qualityPicker = new ComboBox
        {
            ItemsSource = qualityChoices,
            SelectedItem = qualityChoices.First(choice => choice.Key == filter.RnnoiseQuality),
            DisplayMemberPath = "Value",
            ToolTip = "48 kHz RNNoise processing; choose conversion quality for other device sample rates"
        };
        Grid.SetColumn(qualityPicker, 1);
        qualityRow.Children.Add(qualityPicker);
        panel.Children.Add(qualityRow);
        qualityPicker.SelectionChanged += (_, _) =>
        {
            if (_refreshingFilters ||
                qualityPicker.SelectedItem is not KeyValuePair<RnnoiseResamplingQuality, string> choice)
                return;
            QueueFilterSettings(filter.Id, stage => stage with { RnnoiseQuality = choice.Key });
            RefreshFilterRows();
        };

        // Continuous 0.1% control. At exactly 0% the dry high-band DSP
        // path is disabled, preserving noise suppression and avoiding CPU work.
        panel.Children.Add(MakeFilterSlider(
            "High-band mix", filter.RnnoiseHighBandPercent, 0, 100, 0.1, "%",
            value => QueueFilterSettings(filter.Id,
                stage => stage with { RnnoiseHighBandPercent = value })));
        panel.Children.Add(MutedText(
            "High-band mix affects source rates above 48 kHz only. " +
            "WARNING: preserving the original high band can bring background noise back. " +
            "0% = Off (default); 100% restores the full dry high band. " +
            "FIR modes use anti-alias filtering and may increase CPU use."));

        var actions = new StackPanel
        {
            Orientation = Orientation.Horizontal,
            Margin = new Thickness(8, 9, 8, 0)
        };
        var install = new Button { Content = "Add model...", Margin = new Thickness(0, 0, 8, 0) };
        install.Click += (_, _) =>
        {
            var dialog = new OpenFileDialog
            {
                Title = "Install RNNoise weights or a versioned module",
                Filter = "RNNoise module (*.json;*.rnnn)|*.json;*.rnnn|Module manifest (model.json)|model.json|RNNoise weights (*.rnnn)|*.rnnn",
                CheckFileExists = true,
                Multiselect = false
            };
            if (dialog.ShowDialog(this) != true) return;
            try
            {
                var model = Path.GetExtension(dialog.FileName)
                    .Equals(".json", StringComparison.OrdinalIgnoreCase)
                    ? _rnnoiseModels.InstallModule(dialog.FileName,
                        NativeWasapiAudioRoute.ValidateRnnoiseModel)
                    : _rnnoiseModels.Install(dialog.FileName,
                        NativeWasapiAudioRoute.ValidateRnnoiseModel);
                QueueFilterSettings(filter.Id, stage => stage with { RnnoiseModelId = model.Id });
                RefreshFilterRows();
                Status($"Installed RNNoise module: {model.DisplayName}.");
            }
            catch (Exception ex)
            {
                Status("RNNoise install failed: " + ex.Message, true);
            }
        };
        actions.Children.Add(install);
        var refresh = new Button { Content = "Refresh", Margin = new Thickness(0, 0, 8, 0) };
        refresh.Click += (_, _) => RefreshFilterRows();
        actions.Children.Add(refresh);
        var remove = new Button { Content = "Remove model" };
        remove.IsEnabled = selected.Id is not null && selected.Path is not null;
        picker.SelectionChanged += (_, _) =>
        {
            remove.IsEnabled = picker.SelectedItem is RnnoiseModelInfo
            {
                Id: not null, Path: not null
            };
        };
        remove.Click += (_, _) =>
        {
            if (picker.SelectedItem is not RnnoiseModelInfo { Id: not null } model) return;
            if (_route is not null && _filters.Any(x => x.Kind == FilterKind.RnnoiseStandard &&
                x.Enabled && x.RnnoiseModelId == model.Id))
            {
                Status("Stop the route or switch active RNNoise slots before removing this model.", true);
                return;
            }
            if (!ThemedConfirmationDialog.Ask(this, "Remove RNNoise model",
                    $"Remove module '{model.Name}' from this portable installation? " +
                    "Presets referencing it will show Missing module.", "Remove"))
                return;
            try
            {
                _rnnoiseModels.Remove(model.Id);
                RefreshFilterRows();
                Status($"Removed RNNoise module: {model.Name}.");
            }
            catch (Exception ex) { Status("RNNoise removal failed: " + ex.Message, true); }
        };
        actions.Children.Add(remove);
        panel.Children.Add(actions);
        panel.Children.Add(MutedText(selected.Path is null && selected.Id is not null
            ? "Missing model: the filter retains its preset reference until you choose another."
            : selected.Details + "\nProcessing: 48 kHz / 10 ms frames"));
    }
}
