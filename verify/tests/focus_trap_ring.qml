import QtQuick
import QtQuick.Controls.Basic

// Two buttons that send Tab to each other: it never gets to the third.
// expect: KeyNavigation.tab goes round yes -> no -> yes, so Tab never gets to anything else
// tab: yes no
Row {
    Button {
        id: yes
        KeyNavigation.tab: no
    }
    Button {
        id: no
        KeyNavigation.tab: yes
    }
    Button {
        id: help
    }
}
