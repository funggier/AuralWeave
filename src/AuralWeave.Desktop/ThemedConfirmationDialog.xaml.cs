using System.Windows;
using System.Windows.Input;

namespace AuralWeave.Desktop;

/// <summary>Theme-aware modal confirmation. Cancel/Escape leave data untouched.</summary>
public partial class ThemedConfirmationDialog : Window
{
    public ThemedConfirmationDialog(Window owner, string title, string message,
                                    string action = "Replace")
    {
        InitializeComponent();
        Owner = owner;
        ConfirmTitle.Text = title;
        ConfirmMessage.Text = message;
        ConfirmAction.Content = action;
    }

    public static bool Ask(Window owner, string title, string message, string action = "Replace") =>
        new ThemedConfirmationDialog(owner, title, message, action).ShowDialog() == true;

    private void HeaderMouseDown(object sender, MouseButtonEventArgs e)
    {
        if (e.ChangedButton == MouseButton.Left) DragMove();
    }

    private void ConfirmClicked(object sender, RoutedEventArgs e) => DialogResult = true;
    private void CancelClicked(object sender, RoutedEventArgs e) => DialogResult = false;
}
