import QtQuick

// A window's background: a lighter top that fades into the background color.
Rectangle {
    gradient: Gradient {
        GradientStop { position: 0; color: Theme.backgroundTop }
        GradientStop { position: 0.55; color: Theme.background }
    }
}
