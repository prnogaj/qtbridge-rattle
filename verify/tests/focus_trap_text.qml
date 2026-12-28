import QtQuick
import QtQuick.Controls.Basic

// A TextArea types the Tab that it gets, so focus stays in it. KeyNavigation lets it out only
// before the item's own keys.
// expect: Tab can't leave this TextArea, which types it: set KeyNavigation.tab, with KeyNavigation.priority: KeyNavigation.BeforeItem
// tab: out after stuck
Item {
    Column {
        TextArea {
            id: out
            KeyNavigation.tab: after
            KeyNavigation.priority: KeyNavigation.BeforeItem
        }
        Button {
            id: after
        }
        TextArea {
            id: stuck
            KeyNavigation.tab: after
        }
    }
}
