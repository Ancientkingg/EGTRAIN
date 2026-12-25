# Main window

This page describes how the main window shows the case that loaded: the **Loaded Data** dock, the source files of rolling stock and the passengers on the network view. [Getting started](getting-started.md#3-look-at-the-case) introduces the window.

## Review what loaded

The **Loaded Data** dock stays separate from running. Its tree shows the case
with its name and description, the counts of each category, the default and
available scenarios, the validation state, and the state of the run and its
results under **Run**. Advanced mode adds **Format version**, **Case file version**,
**Saved with** and **Source files discovered**. Expand a category to see what
was read for it, such as each rolling stock unit or service. Advanced mode also
shows its source file and the objects read from that file. Imported cases also show the converted,
skipped and unresolved-reference counts from `import_report`. A count of skipped
records, unresolved references or validation messages shows only when it is not
zero, or in advanced mode. **Not present** means the case is usable without that
file. **Not run** means no run has been prepared from the current input.
Advanced mode raises this panel automatically after open. Normal mode leaves it
available through View when you need it.

Double-click infrastructure or signalling rows to focus the existing network
view, validation rows to open the diagnostics table, or a rolling stock unit,
composition, service, or scenario incident to open its existing editor.
Each rolling-stock-unit row owns its parameter, curve, plot, and provenance details.
Rolling-stock-unit provenance is descriptive:
an original parameter or tractive-effort filename is not reopened by the native
runtime. The tractive-effort plot evaluates the same piecewise polynomial as the
runtime and displays speed in km/h and effort in kN.

The rolling-stock editor also has a **Link File...** button on the tabs
**Physical** and **Traction**, for the parameter file and the traction file. These links are session-only absolute local
paths, separate from the descriptive provenance fields, and are cleared when a
case is reopened or replaced; Save As does not relocate or persist them.
Parameter files contain exactly nine whitespace-separated finite values:
traction-unit mass (kg), wagon mass (kg), wagon count, maximum speed (m/s),
maximum deceleration (m/s²), frontal area (m²), resistance coefficient, jerk
(m/s³), and length (m). The passenger capacity, the emergency deceleration and
the control delay of a unit are not in the file, and a link leaves them as they
are. Traction files contain up to 20 nonblank rows, each
with five finite values: starting speed (m/s), ending speed (m/s), and the
coefficients `a b c` for force in N, `a + b*v + c*v*v`. Speed intervals must
have positive width, be ordered, and not overlap.

The label under **Link File...** shows the state of the link. **Unlinked**
means no file is linked. A linked file that exists shows `Linked: <file name>`,
**Up to date** or **Reloaded**, `Not loaded: <reason>` when it cannot be read,
or **Kept your edits** after **Keep Edits** or **Keep Current**. A reload or a
retry that has not finished shows **Linked** or **Retrying**, and during a run
**Linked. Loads after the run**, **Retries after the run** or
**Changed. Reloads after the run**. `File not found: <path>` replaces all of
these when the linked file does not exist, also after **Keep Edits** or
**Keep Current**. It shows the path of the file, and **Retry** stays
available. A conflict between local edits and a changed file is a question,
not a label: the box **Linked File Changed** asks for **Reload** or
**Keep Edits**. A file that changed during a run is asked about when the run
ends; without local edits the second button reads **Keep Current**. While the
results of a run are shown, the question adds
`Reloading discards the results of this run.`

Each linked update is applied only after the complete candidate validates.
Malformed or missing content leaves accepted values unchanged and keeps
**Retry** available. A valid change marks the case dirty only when values
differ and refreshes open input traction plots. Conflicting local edits require
a Keep Edits/Reload decision, grouped for all units sharing the file. Updates
observed during a run are offered after the run completes. Completed result
charts do not change.

## Signals on the network view

A white tick across the track marks each border between two block sections. At the tick stands, for each direction, the signal that protects the section ahead. The [signalling level](signalling-levels.md#signals-on-the-network-view) of that section decides what it looks like:

- without a level and at levels 0, 1 and 5 a signal head, whose colour and mark show the aspect during a run;
- at ETCS Level 2 a marker board, a blue square with a yellow triangle that points at its track. It shows where a train has to stop and no aspect;
- at levels 3 and 4, with moving block, no signal.

The map key has the rows **Stop signal**, **Caution signal**, **Proceed signal**, **Unavailable signal** and **Failed signal** when the network has signal heads, and the row **Marker board (ETCS Level 2)** when it has marker boards. A failed signal shows its red head with a white cross at every level. The check box **Signals** in the dock **Case and Layers** hides the heads, the boards and the ticks together.

## Passengers on the network view

With **Passengers** on in the dock **Case and Layers** (the same switch as **View > Passengers**), a run of a case with passengers shows them on the network view. The switch takes effect from the next run.

- **Platform gauge.** Zoomed in on a station, each platform bar fills up to its capacity with the passengers waiting on it. The fill is teal up to the crowding threshold, amber above it, and red with an end cap over the capacity. The number waiting stands above the bar. When the case keeps passengers off a full platform, the passengers held at the station entrance show as a red bar past the end cap, and the number reads like `99 +12`.
- **Waiting figures.** Zoomed in further, the number gives way to a row of figures, one for each waiting passenger up to the room along the bar and at most 50, with a chip such as `+184` for the rest, and a chip such as `+12 held` for the passengers held at the entrance. A figure of a passenger who planned again wears a badge: purple for left behind, yellow for a missed train and blue for a new route. A passenger with no train to its destination is grey with a red badge.
- **Station count.** Zoomed out, a pill beside the pin of a station gives the total waiting there, in the colour of its most crowded platform.
- **Train load.** A train shows its passengers on board and its capacity, such as `351 / 600`, above its speed.
- **Station card.** A click on a station pin, its count pill or a platform bar opens a card with the number of passengers waiting and those whose first plan failed, every final destination of the waiting passengers, in a list that scrolls when it is long, and the latest three trains. Its tooltips give the numbers of each platform, the totals of the station since the start and the whole call of a train. **List passengers** lists the waiting passengers in the dock **Passenger Monitor**. The card also opens in the replay of a finished run.
- **Passenger Monitor.** The dock of **View > Passenger Monitor** shows one passenger with its journey, its plan and its history, finds passengers by name, ID, station or state, pins up to seven to compare them, and follows one on the network view ([follow a passenger](how-to.md#follow-a-passenger)).

The map key explains the colours in its row **Waiting passengers**, and the badges in the rows **Passenger with no train**, **Left behind**, **Missed train** and **New route**. While the view draws a track closure or a speed restriction, it also has the row **Closed track** or **Speed restriction**. [Read the passengers on the network](how-to.md#read-the-passengers-on-the-network) describes each of them and shows a station card.
