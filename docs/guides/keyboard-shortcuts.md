# Keyboard shortcuts

This page lists the keys that EGTRAIN sets, grouped as the menus are. The other pages write a shortcut as Windows and Linux show it, such as Ctrl+0 for **Fit**. On macOS, Ctrl in a shortcut is the Command key (⌘), and the menus show the shortcut with the macOS symbols of the third column: ⇧ is Shift and ⎋ is Esc. **Settings...** has a shortcut only on macOS, and the other pages write it with the Command key (Command+,). A key that the table shows once works the same on every system.

## File

| Entry | Windows and Linux | macOS |
| --- | --- | --- |
| **File > New Case...** | Ctrl+N | ⌘N |
| **File > Open Case...** | Ctrl+O | ⌘O |
| **File > Save** | Ctrl+S | ⌘S |
| **File > Quit** | Ctrl+Q | ⌘Q, in the application menu |

## Edit

| Entry | Windows and Linux | macOS |
| --- | --- | --- |
| **Edit > Undo** | Ctrl+Z | ⌘Z |
| **Edit > Redo** | Windows: Ctrl+Y, Ctrl+Shift+Z or Alt+Shift+Backspace. Linux: Ctrl+Shift+Z | ⇧⌘Z |
| **Edit > Find...** | Ctrl+F | ⌘F |
| **Edit > Settings...** | none | ⌘, in the **EGTRAIN** menu |

## View

| Entry | Windows and Linux | macOS |
| --- | --- | --- |
| **View > Zoom In** | Ctrl++ | ⌘+ |
| **View > Zoom Out** | Ctrl+- | ⌘- |
| **View > Fit** | Ctrl+0 | ⌘0 |
| **View > Log** | Ctrl+Shift+L | ⇧⌘L |
| **View > Case Validation** | Ctrl+Shift+V | ⇧⌘V |

**Follow** has no shortcut.

## Simulation

| Entry | Windows and Linux | macOS |
| --- | --- | --- |
| **Simulation > Run** | Ctrl+R | ⌘R |
| **Simulation > Pause** | Ctrl+. | ⌘. |
| **Simulation > Stop** | Ctrl+Esc | ⌘⎋ |

While a run is paused, **Pause** reads **Resume** and the same key resumes it. Windows takes Ctrl+Esc to open the Start menu, so on Windows use the **Stop** button of the toolbar or the menu.

## Help

| Entry | Windows and Linux | macOS |
| --- | --- | --- |
| **Help > EGTRAIN Manual** | F1 | F1, and ⌘? |

F1 opens the section of the manual about the window you are in, when the manual has one. It does not work while a dialog that blocks the main window is open, such as **Run simulation** or **Settings**. On macOS the system takes ⌘? to search the **Help** menu, so use F1 there.

## Find

**Edit > Find...** opens a box with a text field and a list of matches.

| Key | Effect |
| --- | --- |
| Up, Down | Choose a match in the list while you type |
| Return or Enter | Go to the chosen match |
| Esc | Close the box |

## Network view

While the network view has the keyboard focus:

| Key | Effect |
| --- | --- |
| Shift+F10 (⇧F10 on macOS), or the Menu key | Open the context menu of the selected item, or of the empty view when nothing is selected |

Mac keyboards have no Menu key; use ⇧F10 there.

## Dialogs

Esc closes a dialog as its cancel button does. Return or Enter presses the default button, which these dialogs set. On macOS a message box shows no title, only its question. The table names such a box by the title that Windows and Linux show, except the update question.

| Dialog | Return or Enter | Esc |
| --- | --- | --- |
| **Run simulation** | **Run simulation** | **Cancel** |
| **Open a Case** | **Open** | **Continue**, or **Cancel** when no case is open |
| **Recover Unsaved Work** | **Recover** when the copy can be opened and its original has not changed; otherwise **Decide Later** | **Decide Later** |
| **Help improve EGTRAIN** | **Not now** | **Not now** |
| **Settings** | **OK** | **Cancel** |
| **Reference route** | **OK** | **Cancel** |
| **About EGTRAIN** | **Close** | **Close** |
| **Unsaved Case** | **Save** | **Cancel** |
| **Save As** | **Case Folder...** when the open case is a case folder; otherwise **Case File...** | **Cancel** |
| **Save Case As Folder** | **No** | **No** |
| **Check for EGTRAIN updates automatically?** | **Check Automatically** | **Don't Check Automatically** |
| **EGTRAIN Update** | **Update and Restart** when EGTRAIN can update itself; otherwise **Open Release Page** | **Later** |
| **Linked File Changed** | **Keep Edits**, or **Keep Current** without local edits | **Keep Edits**, or **Keep Current** without local edits |

## Result windows

The chart windows of **Diagrams**, such as **Speed / distance**, **Delays...**, **Timetable graph...** and **Blocking time...**, and the chart of **Plot Traction Curve** take these keys while the chart has the focus. [Diagram navigation](diagram-navigation.md) describes the mouse and the trackpad.

| Key | Effect |
| --- | --- |
| + or = | Zoom in |
| - | Zoom out |
| 0 or Home | Return to the whole chart |
| Left, Right, Up, Down | Move the view |

## Editors

In the table of stops on the tab **Timetable** of **Editors > Services**, the arrow keys move between the cells, and moving to a cell opens it with its value. Return, Enter or F2 opens the selected cell, as a click does, and typing opens it with what you type. Tab leaves the table while no cell is open. An open cell takes these keys:

| Key | Effect |
| --- | --- |
| Return, Enter | Keep the value and close the cell |
| Tab, Shift+Tab | Keep the value and open the next or the previous cell, also in another row |
| Up, Down | Keep the value and open the same cell of the stop above or below |
| Alt+Down | Open the list of a station or platform cell |
| Esc | Bring the old value back, or take away the row of a new stop that still needs a station or a platform |

In an open list, Up and Down move to another item, and Return or Tab chooses it. A value that cannot be used keeps the cell open until you correct it or press Esc, and the line under the table says why. While a cell is open, Ctrl+Z takes back what you typed in it. Press Esc first to undo the last step of the case.

In the traction curve on the tab **Traction** of **Editors > Rolling Stock Units**, the arrow keys move between the cells and change no number, and Tab leaves the table. Typing into a cell replaces its number; a double click or F2 (Return on macOS) opens the cell with its number. In an open cell, Return or Enter keeps the new number, Esc restores the old one, and Tab keeps the number and opens the next cell.

The table on the tab **Run occurrences** of **Editors > Services** and the table **Import results** of **Editors > Passengers** open no field in a cell: the arrow keys move in the table, and Tab leaves it. In the table of **Editors > Infrastructure**, the arrow keys move between the cells, and moving to a cell that can be changed opens its field. In a cell whose field is a list of tracks or nodes, such as **From node** of an arc, you can type in the list, and the keys up and down still move to another row. A check box opens no field; a click changes it. Tab leaves the table, but while a field is open, Tab keeps its value and moves to the next cell. Tab passes over an editor whose dock is behind the tab of another dock.

While the icon button **Pick** beside **Target** on the tab **Incidents** of **Editors > Scenarios** is on, the network view waits for a click on a signal head, a marker board or a train, and Esc turns the button off.
