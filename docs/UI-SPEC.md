# Vortex Tracker 3 (C# / WinForms) — UI specification

This is a reference for rebuilding the original UI in Slint. It was extracted from the C# WinForms
source at `/mnt/d/Projects/GitHub/VortexTracker-CSharp/VortexTracker` (paths below are relative to
that folder) and checked against the screenshots in `../.github/img/VortexTracker01-04.png`.

Conventions:
- All sizes are logical pixels at 96 DPI. Every form uses `AutoScaleMode.Dpi` with
  `AutoScaleDimensions 96×96`, and the app is `PerMonitorV2` (`VortexTracker.csproj:9`).
- `loc` is the control's Location relative to its parent's client area. A GroupBox's client area
  includes its caption strip.
- WinForms GroupBoxes are used everywhere as plain etched frames, usually with an empty caption.
  Most boxes start at `y = -2`, so the top edge is hidden and only the side and bottom etched
  lines show. Sibling boxes overlap by about 2 px.
- `file:line` refers to the C# source.

---

## 0. Global look

| item | value | source |
|---|---|---|
| Application default font | **Segoe UI 9pt**, set by `Application.SetDefaultFont`. Menus, toolbar, status bar and PluginManagerForm use it. | `Program.cs:33` |
| Main form font | **Microsoft Sans Serif 8.25pt**. Child (song) windows and dialogs inherit it; the Patterns tab and many controls also set it explicitly. | `MainForm.Designer.cs:1434`, `ChildForm.Designer.cs:316` |
| Control chrome | WinForms visual styles (`EnableVisualStyles`): Windows 10/11 light theme. Control face is SystemColors.Control **#F0F0F0**, text black, button border #ADADAD, ListView/TextBox background white. | `Program.cs:31` |
| MDI client background | the theme colour `FullScreenBackground`: #221C1C in the Default theme, #34444E in FruityLoops | `MainForm.cs:5742` |
| Main form ForeColor | Black | `MainForm.Designer.cs:1435` |

The screenshots use a dark colour theme; going by its values, it is most likely **FruityLoops**
(pattern background #34444E). The built-in default is "Default", a light theme (see §6).

---

## 1. Main window (`MainForm`)

Source: `MainForm.Designer.cs:24-1460`; behaviour in `MainForm.cs`.

### 1.1 Form

| property | value |
|---|---|
| Title | `"Vortex Tracker 3.0.0"` (`FullVersString = ProductName + " " + Version.ToString(3)`, `MainForm.cs:1809`, set at `MainForm.cs:2010`; the designer text is `" "`). When the song window is maximised, WinForms MDI appends the child title, giving **`Vortex Tracker 3.0 - [2019_nq_TESTOTUNOHARDCORE.vt2]`** in the screenshot. For the single-window rewrite, use `"<ProductName> <ver> - [<song title>]"`. |
| ClientSize (designer) | 611×579 |
| MinimumSize | 0×440 in the designer. `ResetConstraints` sets it to 0×570 at runtime (`MainForm.cs:958`). |
| Width | With one song open, the main window width is **locked** (MinimumSize.Width = MaximumSize.Width) to the song window's natural width: `pattern width + 8`, or at least the width of the Patterns-tab toolbox row (`MainForm.cs:930-952, 1135`). In the screenshots the outer window is 636 wide, the song area 634. |
| Height | The first time the app runs, the window is placed near the top of the work area and the pattern font size is chosen from the screen height: work-area height ≤1200 → 16pt, ≤1400 → 17, ≤1600 → 18, otherwise 20 (`MainForm.cs:3787-3823`). After that, position, size and maximised state come from the INI file. |
| Icon | `VortexTracker.ico` → `app/ui/images/app-icon.ico` |
| Other | `IsMdiContainer`, `KeyPreview`, `AllowDrop` (drop files to open them) |
| Docking order (top to bottom) | MenuStrip (h 24), ToolStrip (h 25), MDI client, StatusStrip (h 22) |

### 1.2 Menu bar (`MainMenu1`, `MainForm.Designer.cs:506-930`)

The texts below are the **runtime** texts. Each item is bound to a `UIAction`
(`MainForm.cs:181-288`), and the action overwrites the designer text and assigns the icon
(`UIAction.cs:96-157`; `menu text` = the part after `|` in the action text). The icons come
from `ImageList1` (Icons/N.png, §4).

The menus show **no shortcut text**: no item sets `ShortcutKeyDisplayString` or `ShortcutKeys`,
apart from Insert/Delete in the position context menu. The "Key" column lists the effective
default hotkey from `HotKeys.cs:115-163`, which the user can rebind in Options → HotKeys. Showing
these as shortcut text is recommended. The UIAction constructor also carries a second,
Delphi-encoded shortcut (`(Keys)16462` = `$4000|'N'` = Ctrl+N, and so on). Nothing dispatches
it, but it records the intended classic bindings, so it is given in brackets.

**File** (text `File`, no mnemonic)

| # | text | icon | key | notes |
|---|---|---|---|---|
| 1 | &New | Icons/6 | [Ctrl+N] | |
| 2 | New &Turbo Sound | Icons/6 | [Ctrl+Shift+N] | opens a 2-chip TS song |
| 3 | New Turbo Sound 3 | Icons/6 | | 3-chip |
| 4 | Join Tracks... | – | | Enabled only when more than 1 song is open (`MainForm.cs:6612-6638`). The toolbar-less "Join" button in the song window is the same action. |
| 5 | &Open | Icons/7 | [Ctrl+O] | |
| 6 | Open &Demo Song ▸ | – | | Submenu filled at runtime with the .vt2 files from the DemoSongs folder, sorted by name, shown without extension, with a separator wherever the leading year prefix (`2018_`, `2019_`, `2022_`) changes (`MainForm.cs:1920-1950`). 13 songs ship in `Resources/DemoSongs/DemoSongs.zip`. |
| 7 | &Close | – | [Ctrl+W] | |
| 8 | &Save | Icons/8 | [Ctrl+S] | |
| 9 | Save &As... | – | | |
| 10 | Save As 2 modules.. / Save As 3 modules.. | – | | Visible only when enabled, i.e. when this is a joined TurboSound song. The text switches to "3" when there are two TS partners (`MainForm.cs:6195-6203`). |
| 11 | Save as Template | – | | designer text "Set As Startup Template" |
| — | separator | | | |
| 12 | Export to WAV... | – | | opens ExportWavOptionsForm |
| 13 | Export PSG... | – | | |
| 14 | Export YM... | – | | |
| 15 | Exports ▸ | – | | submenu: **Save In SNDH (Atari ST)**, **Save With ZX Spectrum Player** (opens ExportZXForm) |
| — | separator | | | |
| 16 | Options | Icons/21 | Ctrl+Shift+O | toggles OptionsForm |
| — | separator | | | |
| 17-22 | `1: name.vt2` … `6: name.vt2` | – | | Recent files: up to 6, file name only, numbered. Hidden when empty (`MainForm.cs:2920-2945`). |
| — | separator | | | visible only if recent file 1 is visible |
| 23 | E&xit | – | | |

**Play** (text `Play`)

| text | icon | key |
|---|---|---|
| Play/Stop | Icons/18; switches to Icons/20 while this song plays (`MainForm.cs:6059`) | Space |
| Play From Line | Icons/18 | F5 |
| Play From Start | Icons/38 | F6 |
| Play Pattern | Icons/40 | F7 |
| Play Pattern From Start | Icons/41 | F8 |
| Stop | Icons/20 | Esc |
| — separator | | |
| Toggle Looping (checkable) | Icons/37 | Ctrl+L |
| Toggle Looping All (checkable) | Icons/39 | Ctrl+Alt+L |
| — separator | | |
| Toggle Samples | Icons/31 | Ctrl+M |

**&Edit**

| text | icon | key |
|---|---|---|
| Undo | Icons/3 | Ctrl+Z |
| Redo | Icons/4 | Ctrl+Shift+Z |
| — | | |
| Cu&t | Icons/0 | [Ctrl+X] |
| &Copy | Icons/1 | [Ctrl+C] |
| &Paste | Icons/2 | [Ctrl+V] |
| — | | |
| Copy to OpenMPT | Icons/44 | Ctrl+Shift+M |
| Copy to Renoise | Icons/44 | Ctrl+Shift+R |
| Copy to FamiTracker | Icons/44 | Ctrl+Shift+F |
| — | | |
| Toggle Samples | Icons/31 | Ctrl+M |
| Tracks Manager | Icons/42 | Ctrl+T |
| Global Transposition | Icons/36 | – |
| Plugin Manager | Icons/53 | – |

**&Window**: `&Maximize`, then `&Normal` [Ctrl+Alt+G]. These maximise or restore the *main*
window (`MainForm.cs:6242-6256`). There is no MDI window list, tile or cascade.

**&Help**: `&About...` opens AboutForm.

Enable rules: each action has an `_Update` handler in `MainForm.cs`. Most song actions are
disabled when no song is open or while exporting. Undo/Redo depend on the undo stack;
Cut/Copy/Paste depend on focus and selection.

### 1.3 Context menus owned by MainForm

**PopupMenu1: position strip** (`MainForm.Designer.cs:949-1160`; enable logic `MainForm.cs:5660-5710`)

1. Set Color ▸ — `Light5`, `Light4`, `Light3`, `Light2`, `Light1`, `Default`, `Red`, `Green`,
   `Blue`, `Maroon`, `Purple`, `Gray`, `Teal`. These map to palette indices 13,12,11,10,9,0,1..7
   (§2.3). Each item is owner-painted with its colour (`*_Paint`, `MainForm.cs:5608+`).
2. Reset Color
3. —
4. Set Loop Position [L] (checked when applicable)
5. —
6. Insert Position — shows the `Ins` shortcut
7. Delete Position / Delete positions — shows `Del`
8. Duplicate Position(s) [Ctrl+D]
9. Clone Position(s) [Ctrl+Shift+D]
10. —
11. Change Patterns Length...
12. —
13. Renumber Patterns *(visible only when more than 1 position is selected)*
14. Fill Empty Positions *(same rule)*
15. Clean Selected Pattern(s)

**PopupMenu2: pattern editor** (`MainForm.Designer.cs:1166-1360`). Undo, Redo, —, Copy, Cut,
Paste, Merge, —, Copy To... ▸ (Copy to OpenMPT / Renoise / FamiTracker), —, Transpose +1, −1,
+3, −3, +5 (designer text "Tranpose +5"; the runtime action text is "Transpose +5"), −5, +12,
−12, —, Expand Pattern [Ctrl+Shift+/], **Compress Pattern** [Ctrl+Shift+Num*] (designer text
"Shrink Pattern"), Split Pattern [Alt+X], Pattern Packer [Ctrl+P], —, Swap Channels Left
[Ctrl+Alt+Left], Swap Channels Right [Ctrl+Alt+Right]. The two Swap items are visible only when
enabled. The transpose keys are Num +/−, Shift+Num ±3, Ctrl+Shift+Num ±5, Ctrl+Num ±12.

**PopupMenu3: toolbar groups** (`MainForm.Designer.cs:1365-1395`). Checkable items `File` ✓,
`Play`, `Track Tools` ✓ show or hide toolbar button groups (`SetBar`, `MainForm.cs:5050-5080`).
Persisted as INI `ToolBar0..2`.

### 1.4 Toolbar (`ToolStrip1`, `MyToolStrip`; `MainForm.Designer.cs:245-500`)

The toolbar sits at 0,24 and is 611×25. Image buttons are 23×22 with 16×16 icons. Separators are
6 px wide. Tooltips are the action hint text, which contains a `Short|Long` pair (e.g.
`New|Create a New File`). WinForms shows the whole string as is; show the left part as the
tooltip and the right part in the status bar. The toolbar clicks through on the first click
(`Controls/MyToolStrip.cs`).

The rewrite has since replaced the "new asset" PNGs below (and the tab, menu and
Options icons) with symbolic SVGs, `app/ui/icons/<name>.svg`, made from Tabler Icons by
`app/ui/icons/make_icons.py` (which lists the mapping) and drawn in the window theme's
glyph colour; the menus use the pre-coloured `icons/dark/` set in the Dark theme.

| # | name | icon | new asset | tooltip / action | toggle |
|---|---|---|---|---|---|
| 1 | NewButton | Icons/6 | toolbar-new.png | New — File→New | |
| 2 | FileOpenButton | Icons/7 | toolbar-open.png | Open | |
| 3 | FileSaveButton | Icons/8 | toolbar-save.png | Save | |
| – | separator | | | | |
| 4 | UndoButton | Icons/3 | toolbar-undo.png | Undo | |
| 5 | RedoButton | Icons/4 | toolbar-redo.png | Redo | |
| – | separator | | | | |
| 6 | PlayStopButton | Icons/18; Icons/20 while playing | toolbar-play.png / toolbar-stop.png | Play/Stop (the action hint is empty) | |
| 7 | PlayFromStartButton | Icons/38 | toolbar-play-from-start.png | Play From Start\|Play Module From Start | |
| 8 | PlayPatternFromCurrentLineButton | Icons/40 | toolbar-play-pattern.png | Play Pattern\|Play Current Pattern From Current Line | |
| 9 | PlayPatternFromStartButton | Icons/41 | toolbar-play-pattern-from-start.png | Play Pattern From Start\|… | |
| 10 | ToggleLoopingButton | Icons/37 | toolbar-loop.png | Loop\|Toggle Looping | **yes** (CheckOnClick; pressed look when checked) |
| 11 | LoopAllFilesButton | Icons/39 | toolbar-loop-all.png | Loop All\|Toggle Looping Among All Opened Files | **yes** |
| – | separator | | | | |
| 12 | ToggleSamplesButton | Icons/31 | tab-samples.png | Toggle Samples\|Switch On/Off Standalone Samples (toggles the ToggleSamplesForm window) | |
| 13 | TracksManagerButton | Icons/42 | toolbar-tracks-manager.png | Tracks Manager\|Copy/Move/Swap/Transpose Tracks | |
| 14 | GlobalTranspositionButton | Icons/36 | toolbar-global-transposition.png | Global Transposition\|Transpose Channel/Pattern/Module | |
| 15 | PluginManagerButton | resx `PluginManagerButton.Image` (pixel-identical to Icons/53) | toolbar-plugin-manager.png | Plugin Manager | |
| – | separator | | | | |
| 16 | ChipButton | **text** `YM` or `AY`, 29×22 | – | Chip\|Toggle sound chip [Ctrl+Alt+C]. The text shows the chip being emulated (`MainForm.cs:3072`). | cycles |
| 17 | ChannelsButton | **text** `ABC`, 34×22 | – | Channels\|Toggle channel allocation [Ctrl+Alt+A]. Cycles through `Mono, ABC, ACB, BAC, BCA, CAB, CBA` (`MainForm.cs:3121-3171`). | cycles |
| 18 | OptionsButton | Icons/21 | toolbar-options.png | Options | |
| 19 | VolumeTrackBar | TrackBar hosted in the toolbar (`Controls/ToolStripTrackBar.cs`) | – | Global volume. **Range 0..64**, TickFrequency 4, horizontal, designer Value 0; the INI default `GlobalVolume` is **56** (`MainForm.cs:3720`). Width 100 in the designer; at runtime it grows to fill up to the song's right edge, max 250 (`MainForm.cs:1387-1422`). In the screenshot the thumb sits near the right end. | |

### 1.5 Status bar (`StatusBar`, `MainForm.Designer.cs:203-240`)

The status bar is 22 px tall, with `SizingGrip=false` and `AutoSize=false`. All four labels have
borders on all sides. Double-clicking panel 1 copies its text to the clipboard
(`MainForm.cs:7050-7072`).

| panel | width | content |
|---|---|---|
| 0 `StatusLabel0` | Spring (fills the rest); left-aligned | Context help for the editor cell under the cursor, set from `Tracks.DoHint` (`Tracks.cs:1350-1437`), `Samples.cs:157-232` and `Ornaments.cs:425`. Examples: `Envelope Generator Period (Hex Range 0-FFFF).`, `Tone Mask:`. In the screenshot only the first line shows. |
| 1 `StatusLabel1` | auto (text width) | `"{posBeginInts}:{lineInts}:{totalInts}"` in interrupts, e.g. **`0:0:3327`**; `0:0:0` when there are no positions (`ChildForm.cs:11877-11891`) |
| 2 `StatusLabel2` | auto | `"{IntsToTime(pos)} / {IntsToTime(total)}"`, e.g. **`0:04 / 1:08`**; `0:00 / 0:04` when empty (`ChildForm.cs:11912`) |
| 3 `StatusLabel3` | 48 | render/perf stat, e.g. **`000 ms`** (designer default; updated by an `UpdatePerformanceStats` event, `MainForm.cs:7228`) |

### 1.6 MDI area: how it maps to a single window

Logic: `MainForm.cs:1200-1350` (`SetChildsPosition`) and `MainForm.cs:769-930`.

- **One song open** (the normal case): the child is **maximised and borderless**, so the song's
  TabControl fills the client area.
  - Main window restored: `TabControl.Left = 0`, **`TabControl.Top = 10`**. The gap is filled by
    `TopBackgroundPanel`. The TabControl height fills the work area.
  - Main window maximised: the TabControl keeps its natural width and is **centred
    horizontally**.
- **Several songs open** (TurboSound or plain multi-file): every child is a normal, sizable MDI
  window with its natural width, placed **side by side left-to-right** and stretched to full
  height (`MaximizeChilds`). Joined TurboSound partners are reordered next to each other
  (`MultitrackReorder`). There is no tabbed document UI and no window list.
- Window titles: `New Module {n}` (`MainForm.cs:1614`), the file name (`ChildForm.cs:7716`), or
  `Template Song`.
- **Rewrite suggestion:** a single window holding one song view. For TurboSound, show the 2 or
  3 song views side by side in that window, matching the original layout. The Window menu only
  needs Maximize and Normal.

---

## 2. Song window (`ChildForm`)

Source: `ChildForm.Designer.cs:220-2140`. The dynamic layout is in `ChildForm.cs:848-1260`
(`ResizeChannelsBox`, `FitSampleBox`, `PrepareForm`, `AutoResizeForm`).

Form: ClientSize 634×665, Text `"Module"`, MaximizeBox and MinimizeBox off, MinimumSize 634×0,
AutoScroll (`ChildForm.Designer.cs:2122-2137`).

Top-level children: `TabControl`, `MuteButton`, `SoloButton`, `TopBackgroundPanel`.

### 2.1 TabControl (`MyTabControl`, `ChildForm.Designer.cs:288-297`)

The TabControl is at 0,0. Designer size is 634×665. At runtime its width is
`Tracks.PatternWidth + 8`, but never less than the toolbox row (`JoinTracksBox.Right + 6`).
Pages are at (4,24), 626×637. Tab icons come from MainForm.ImageList1 (`ChildForm.cs:185`).
`MyTabControl` paints its header strip in BackColor (#F0F0F0).

| order | page | text | icon | new asset |
|---|---|---|---|---|
| 0 | PatternsTab | Patterns | Icons/29 | tab-patterns.png |
| 1 | SamplesTab | Samples | Icons/31 | tab-samples.png |
| 2 | OrnamentsTab | Ornaments | Icons/30 | tab-ornaments.png |
| 3 | OptionsTab | Options | Icons/21 | toolbar-options.png |
| 4 | InfoTab | Info | Icons/43 | tab-info.png |

**Mute and Solo** (`ChildForm.Designer.cs:1810-1827`). Both are CheckBoxes with
`Appearance=Button` (toggle buttons), 45×20, at Top 4. They sit on the right of the tab header
row: `Mute.Left = TabControl.Right − 2·45 − 16`, `Solo.Left = Mute.Right + 2`
(`MainForm.cs:1315-1316`). Texts are `Mute` and `Solo`. They mute or solo the whole song, which
is useful with TurboSound.

### 2.2 Patterns tab

The rows from top to bottom match screenshot 01. Every GroupBox is caption-less.

**Row 1: toolboxes** (y = −2, height 58)

| box (loc, size) | contents (loc in box, size) |
|---|---|
| **PatternBox** (−2,−2) 168×58 | `Load` Button (2,10) 45×21 · `Save` Button (2,32) 45×21 · Label `Pattern` (60,15) · NumUpDown **PatternNumUpDown** (60,32) 40×20, range 0..84 (`VTModule.MaxPatternIndex`), value = current pattern · Label `Length` (113,15) · NumUpDown **PatternLenUpDown** (113,32) 40×20, range 1(?)..256 (`MaxPatternLength`). The screenshot shows 64. |
| **SpeedBox** (164,−2) 86×58 | Label `Speed/BPM` (14,15) · **SpeedBpmUpDown** (14,32) 58×20, `ValidateValue=false`. The display text is `"{speed} / {bpm}"`, without spaces (`"{speed}/{bpm}"`) when the digits total more than 4, where `bpm = round(intFreq·60 / (speed·4·1000))`. Screenshot: **`2 / 366`** (`ChildForm.cs:10669-10681`). |
| **OctaveBox** (248,−2) 68×58 | Label `Octave` (14,15) · **OctaveUpDown** (14,32) 41×20, range 1..8, default 1 (the INI value applies) |
| **AutoStepBox** (314,−2) 90×58 | **AutoStepButton**: CheckBox, Appearance=Button, `Auto Step`, (14,11) 68×20 · **AutoStepUpDown** (14,32) 67×20, range −256..256, default 0. Ctrl+0..9 sets the step. |
| **AutoEnvBox** (402,−2) 94×58 | **AutoEnvButton**: toggle `Auto Env`, (14,11) 66×20 · three buttons 22×20 at (14,32), (36,32), (58,32) with texts `1`, `:`, `1`, showing the ratio **`1 : 1`**. Clicking the numbers cycles the ratio; `:` steps through the standard ratios (`ChildForm.cs:12200-12255`). |
| **ToneTableBox** (494,−2) 81×58 | Label `Tone Table` (12,15) · **ToneTableUpDown** (13,32) 55×20, range 0..4, default = Options DefaultTable (2 in the screenshot). Tooltip `Table #n: <name>`. |
| **JoinTracksBox** (573,−2) 55×58 | **JoinTracksButton** `Join` (6,17) 43×20, bound to the Join Tracks action and enabled only when more than 1 song is open · **DisconnectButton**, a flat 9×9 image button at (37,9) showing `Close_Disabled.png` (8×8, grey ×) when not joined and `Close.png` (red ×) when joined. It is enabled only when joined; clicking it asks "Are You Sure You Want to Disconnect the Track?" · **JoinLabel** (6,37) 43×14, centred, `-- - --`, or `T1 - T2` naming the partner window numbers (`MainForm.cs:6626-6632`). |

**Row 2: title and author** (TrackInfoBox (−2,49), 628×34)

- `TitleTextBox` (2,9), 231×20, MaxLength 32.
- Label `by` (239,13), 22×13.
- `AuthorTextBox` (256,9), 233×20, MaxLength 32.
- At runtime the box width is `mainWidth + 20` and `Title.Width = mainWidth/2 − by.Width − 2`.
  Author has the same width minus 1, right-aligned at `mainWidth − width − 6`. `by` is at
  `mainWidth/2 − 8` (`ChildForm.cs:1094-1102`).

**Row 3: position strip** (`PositionsGrid`, MyDataGridView, (0,85); width = tab width)

The strip is a single-row grid. It has no headers or borders, cell select only, single select via
code, a horizontal scrollbar, drag-and-drop to move, copy or clone (Ctrl/Shift), and PopupMenu1
as its context menu.

- **Font:** Microsoft Sans Serif **Bold**. Size from Options "PositionSize" (INI default **2**):
  0→8pt, 1→10, 2→**12**, 3→14, 4→16, 5→18 (`ChildForm.cs:9933-10031`).
- **Cell width** = `3 × width("0") + 4`.
- **Row height** = `charHeight + round(13·dpi/96) + addHeight`.
- **Grid height** = row height + the system horizontal scrollbar height.
- **Column count** = max(visible columns, number of positions + 1), plus one if there is room
  left. Empty cells hold `...`.
- **Cell painting** (`ChildForm.cs:10033-10130`):
  - Background = `GridColors[Positions.Colors[col]]` (§6.2).
  - Text colour: **black** when the colour index is 0 or greater than 8 (white and the light
    colours), otherwise **white**.
  - **Selected cell:** background **#062142**, text white (screenshot: position 0).
  - Text is the pattern number, centred.
  - Empty cells (`...`) show three 2×2 dots, 6 px apart, centred, 10 px above the bottom.
  - **Loop position:** the cell value carries an `L` prefix, which is stripped for display. A
    small **down triangle** is drawn at the top centre: glyph `4` of the **Arrows** font at
    PosArrowSize (8pt at size 2), colour **#A40D0D** on light backgrounds, otherwise the text
    colour. Screenshot: the red marker over position 3.
  - **Current play/edit position** (`PositionIndex`): a small **up triangle** (Arrows glyph `3`)
    at the bottom centre, in the text colour. Screenshot: the white ▲ under 0.
  - Grid lines: #C0C0C0, 1 px on the right edge and bottom edge of every cell.
- **Scrollbar:** a standard horizontal scrollbar under the strip. In the screenshot it is the
  thin grey bar at y≈240.

**Row 4: channel header** (y = PositionsGrid.Bottom − 3; every box 33 high)

- **AutoHLBox** (0,131 in the designer), 97×33:
  - **AutoLL**, a Button `0` (1,9) 20×20. Left-click opens **LowLightMenu1**: `0: Disabled`,
    `1: [x][ ]`, `2: [ ][x]`, `3: [x][ ][ ]`, `4: [ ][x][ ]`, `5: [ ][ ][x]`,
    `6: [x][ ][ ][ ]`, `7: [ ][x][ ][ ]`, `8: [ ][ ][x][ ]`, `9: [ ][ ][ ][x]`. This is the
    low-light (secondary highlight) template; the button text becomes the chosen number.
  - **AutoHLCheckBox**, a toggle button `Auto` (20,9) 37×20, text centred. Auto highlight step.
  - **StepHLUpDown** (58,9) 34×20, range 0..256: the highlight step.
  - At runtime the box spans up to the line-number/envelope separator (`SeperatorX[2]`). Auto
    fills the space between `0` and the updown.
- **ChannelABox, ChannelBBox, ChannelCBox** (designer x 96, 240, 384; about 142–145 wide). Each
  holds toggle buttons (CheckBox, Appearance=Button):
  - `Mute A` (or `Mute B` / `Mute C`), 50×20.
  - Then **`S`** (solo), **`T`**, **`N`**, **`E`**, each 20×20.
  - **Runtime layout** (`ChildForm.cs:848-871`): each box spans exactly its channel's pattern
    column (`SeperatorX[i+2]+4` to `SeperatorX[i+3]`). S/E/N/T are right-aligned in the order
    `T N E S` from left to right (each overlapping the previous by 1 px). Mute fills the rest.
    Its text becomes just `A`/`B`/`C` when it is narrower than 43 px. This produces the
    screenshot row: **`0 | Auto | 0 | Mute A T N E S | Mute B T N E S | Mute C T N E S`**.
  - Tooltips switch between Mute and Unmute (or Solo and Unsolo) Channel, Tone, Noise and
    Envelope (`ChildForm.cs:10819-10849`).
  - Box order follows the channel allocation (ABC, ACB, …) through `ChannelMetrics`
    (`ChildForm.cs:1229-1260`).

**Row 5: pattern editor** (`Tracks`, an OpenGL control created in code: `ChildForm.cs:1383`,
`Tracks.cs`)

- Top = channel row bottom + 1. Height = tab height − Top − InterfaceBox height.
- Width = `PatternWidth = 52 chars × charWidth + 2`, or 53 chars when "decimal line numbers" is
  on (`Tracks.cs:389-418`).
- Font: **EditorFont** (§5).
- Channel separators at char columns 2.5, 7.5, 10.5, 24.5 and 38.5.
- The cursor line is always the vertical centre (`FitNumberOfLines`, `Tracks.cs:188-193`), so
  the upper half is empty at the start of a pattern. That is the big blank area in the
  screenshot. While playing, the upper half shows VU bars using Bar1/2/3.png
  (`Tracks.cs:1275-1335`).
- Context menu: PopupMenu2.

**Row 6: InterfaceBox** (0,604), 626×33. Top = Tracks bottom; width = mainWidth + 10.

| control | text | loc | size | runtime x |
|---|---|---|---|---|
| EnvelopeAsNoteCheckBox | Envelope as Note | (12,13) | 117×17 | 12 |
| UseLastNoteParamsCheckBox | Use Last Note Params | (220,13) | 137×17 | centred: `mainWidth/2 − w/2`; key Shift+Esc |
| MoveBetweenPatternsCheckBox | Move Between Patterns | (398,13) | 146×17 | right: `mainWidth − w`; key Shift+` |

(`ChildForm.Designer.cs:362-399`, `ChildForm.cs:1090-1093`)

### 2.3 Samples tab (screenshot 02)

**Thumbnail strip** (`SamplesGrid`, (0,0), 626×64, MS Sans Serif 9 Bold, horizontal scrollbar)

- 31 columns of **24 px**; row height 64 (`ChildForm.cs:799-810`).
- Labels `1`..`9`, `A`..`V`.
- Cell painting (`ChildForm.cs:17797-17905`):
  - Top area: background `SamOrnBackground`.
  - Label band: y = top+33, height 15. Its background is #F0F0F0 (SystemColors.Control), or
    `SamOrnSelBackground` when selected. Label text is black, or white when selected.
  - Mini graph, one pixel row per tick, looping after the end:
    - Volume bar 0..15 px. Pen #A0A0A0 (dark theme) or #808080 (light theme); after the loop
      point #808080 or #A0A0A0.
    - Tone dot, colour #E0E0E0 (dark) or #303030 (light).
    - Noise dot #40A0FF.
    - Envelope dot #60FF60.
    - "Light theme" means R+G+B of the background > 0x180.
  - **Red 3×3 dot** at (cell.Right−6, labelTop+3) when the sample is **used** anywhere in the
    module (`SampUsage`, computed in `RecalcSampOrnUsage`, `ChildForm.cs:16504-16530`).
    Screenshot: `2• 3• 4• …`.
  - Grid lines #C0C0C0: a horizontal line at y+33, plus the right and bottom edges.
- Right-click opens **SamplesMenu**: Cut Sample, Copy Sample, Paste Sample, —, Clear Sample, —,
  Swap Samples, Pack Samples.

**Left column**

- **SamplesTestFieldBox** (0,63), 345×51:
  - **SampleTestLine**, a custom control (`TestLine.cs`) at (7, Load.Top). It is 21 characters
    wide in TestLineFont (Consolas Bold 15) with a **white** background, showing
    `....|..|C-4 1F.F ....`.
  - `Load` and `Save` buttons, 49 px wide, placed 7 px and then 4 px to the right of the test
    line. Their height matches the test line.
- **SampleEditBox** (0,108), 345×329: holds the **Samples** editor (`Samples.cs`, GDI-drawn) at
  (7,13).
  - Width = 40 chars × charWidth, at least 400.
  - Height runs down to SampleOpts.
  - Background `SamOrnBackground`.
  - On the right of each row are amplitude bars: blocks of 1 char each, `SamOrnText` or the
    selection colour (`Samples.cs:868-885`). These are the light-blue blocks in the screenshot.
  - Arrows-font ▲▼ mark accumulation and slide.
  - A separator 2 px wide sits at 2.5 chars.

**Right column** (x = left column width − 2; width = tab width − left column)

- **NextPrevSampleBox**: `<<` and `>>` buttons, each half the width, height 25.
- **SampleBox** (designer (343,108), 183×166). The layout is recomputed in `FitSampleBox`
  (`ChildForm.cs:924-985`):
  - Label `Sample` (16,18), **SampleNumUpDown** (16,37) 48×23, range 1..31.
  - Label `Length` (85,18), **SampleLengthUpDown**, hex, 2 digits, range 1..64 (`01`).
  - Label `Loop` (16,70), **SampleLoopUpDown**, hex, 2 digits, range 0..63 (`00`).
  - `Copy` (85,70) 48×21 and `Paste` (85,91) 48×21.
  - `Unloop` (16,128) and `Clear` (85,128), each 48×21.
- **SampleBrowserBox**, filling the space down to the bottom:
  - When the browser is **hidden**, a flat bold button `- - -` (16,32), 153×12, sits at the
    top. Clicking it shows the browser.
  - When **visible**: a **DriveSelect** combo at (9,14) with the width of the browser, then the
    **FileBrowser** listbox below it, then a `- - -` button underneath to hide it again
    (§2.6). The INI setting `SampleBrowserVisible` controls which state applies.
- **SampleOpts** (0, tabHeight − 38 − 1), height 38:
  - CheckBox `Tone Shift as Note` (8,14).
  - A separator line (a 1×20 GroupBox) at x 130.
  - Label `Editor Octave:` (135,15), a bold Label holding the value (221,16), and
    **SampleOctaveNum** (238,11) 41×23, range 1..8.
    **These three, and the separator, are visible only while Tone Shift as Note is checked**
    (`ChildForm.cs:16998-17009`).
  - Separator (286,10).
  - Button `Recalc Tones` 91×23, right-aligned 8 px from the edge of SampleEditBox.

### 2.4 Ornaments tab (screenshot 03)

The layout is the same as the Samples tab, with these differences:

- **OrnamentsGrid**: 31 columns of **27 px**, row height 64.
  - Mini graph: 2×2 note dots per step. Dot colour comes from `NoteCol[pal, semitone]`, with
    octave bars to the left or right in `OctCol` (`ChildForm.cs:17922-18050`).
  - The usage dot (red) and the label band work as in Samples.
  - Context menu **OrnamentsMenu**: Cut Ornament, Copy Ornament, Paste Ornament, —, Clear
    Ornament, —, Swap Ornaments, Pack Ornaments.
- **OrnamentsTestFieldBox** (0,63), 369×51: test line plus `Load` and `Save`.
- **OrnamentEditBox** (0,108), 369×355: the Ornaments editor, drawn with GDI.
  - It shows `OrnColumnCount` columns of `NN ±XX`.
  - Separators use `SamOrnSeparators`.
- **NextPrevOrnBox**: `<<` and `>>`, each at most 110 wide.
- **OrnamentBox** (367,108), 154×158:
  - `Ornament` label with **OrnamentNumUpDown** (16,37), range 1..15.
  - `Length` label with an updown, hex, 01..64.
  - `Loop` label with an updown, hex, 00..63.
  - `Copy` and `Paste` (49×19).
  - **`Clear Ornament`**, 121×21 at (16,122), spanning both columns.
- **OrnamentsBrowserBox**:
  - The same as the sample browser, but the DriveSelect header shows the home entry as
    **`Ornaments`** with the home icon (Icons/46) on a highlighted bold row (screenshot 03).
  - The browser lists `[..]` and `*.vto` files.
- **OrnamentOpts**:
  - `Tone Shift as Note`, separator, `Editor Octave:`, value and updown (1..8). The octave
    controls are hidden unless Tone Shift as Note is checked.
  - There is no Recalc button.

### 2.5 Options tab (per-song)

The tab holds **TrackOptsScrollBox**, a Panel at (0,2), 545×623, borderless, that scrolls.

| control | type | text / items | loc | size | notes |
|---|---|---|---|---|---|
| ChipFreqBox | RadioGroup, 2 columns | caption ` Chip Frequency For Track `. Items: `0.894887 MHz (NES NTSC)`, `0.8313035 MHz (NES PAL)`, `1.7734 MHz (ZX Spectrum)`, `1.75 MHz (Pentagon 128K)`, `1 MHz (Amstrad CPC)`, `1.5 MHz (Vectrex console)`, `2 MHz (Atari ST)`, `3.5 MHz`, then 13 entries `NNNNNNN Hz (Natural X/Ym for 4th table)` from 1520640 to 3041280, then `Manual (Hz)` | (8,14) | 489×283 | ManualHz TextBox (338,240) 52×23, MaxLength 7, placed `Buttons[20].Left + 95` |
| IntFreqBox | RadioGroup, 2 columns | ` Interrupt Frequency For Track`. Items: `48.828 Hz (Pentagon 128K)`, `50 Hz (ZX Spectrum / PAL)`, `60 Hz (Atari ST / NTSC)`, `100 Hz (Twice per INT)`, `200 Hz (Atari ST)`, `48 Hz (Non-fractional BPM)`, `Manual (Hz)` | (8,316) | 489×118 | ManualIntFreq TextBox (347,380) 52×23, MaxLength 8, placed `Buttons[6].Left + 95` |
| VtmFeaturesBox | RadioGroup | ` Features level `: `Pro Tracker 3.5`, `Vortex Tracker II (PT 3.6)`, `Pro Tracker 3.7` | (8,453) | 212×91 | default = `VTModule.FeaturesLevel` |
| SaveHeaderBox | RadioGroup | ` Save With Header `: `"Vortex Tracker II 2.0 module:" Where Possible`, `"ProTracker 3.x Compilation Of" Always` | (232,453) | 265×91 | |
| HelpBox | GroupBox | | (8,25) | 489×40 | Visible=false, unused |

The widths are recomputed so that each box spans the panel width minus the scrollbar width
(`ChildForm.cs:1214-1222`). RadioGroup layout is in `Controls/RadioGroup.cs:92-124`: 3 px
padding, the column width is the box width divided by the number of columns, and items wrap to
the next column when they reach the bottom.

### 2.6 Info tab

The tab holds **TrackInfoGB** at (0,−2), 529×545 at design time; at runtime it fills the tab.

- `B` (8,16), `I` (40,16) and `U` (72,16) buttons, each 25×23. B is bold, I is (also) bold, and
  U is bold+underline. They format the selection.
- CheckBox `Show Info When Track Is Loaded` (112,20), 217×17.
- Button `View` (456,16), 57×23, right-aligned to the panel. It toggles read-only view and edit.
- **TrackInfoPanel** (8,48), 513×481, holds **TrackInfoRTB**:
  - A RichTextBox with font **Courier New 12**, background **#FFFBF0** (cream), read-only.
  - Vertical scrollbar, anchored top, bottom and left.

### 2.7 Sample and ornament file browser

The browser and its drive selector are created in code (`FileBrowser.cs`, `DriveSelect.cs`).

- **FileBrowser** (ListBox, owner-drawn):
  - Font: Arial, size `clamp(EditorFont.Size − 9, 10, 12)` (`ChildForm.cs:1469`).
  - ItemHeight 18.
  - Background `SamOrnBackground`; text `SamOrnText`, or `SamOrnSelText` when selected.
  - Selection background: the system highlight (#0078D7, from `DrawBackground`).
  - Entries are `[..]`, then `[subdir]` names, then files.
  - Bracketed entries are drawn **bold**.
  - Single click previews a file; double click loads it.
  - Context menu **FileBrowserPopup**: `Save sample here` (Icons/52; reads "ornament" in the
    Ornaments tab), —, `Rename` (Icons/48), `Delete` (Icons/51), `New Folder` (Icons/50),
    `Set as User Folder` (Icons/49).
- **DriveSelect** (ComboBox, DropDownList, owner-drawn, bold):
  - Items: drive letters `C:` and so on, with icon Icons/45.
  - `*Samples` or `*Ornaments` is shown without the `*` and with the home icon Icons/46.
  - The user quick folder uses Icons/47.
  - Selected row: `SamOrnSelBackground` / `SamOrnSelText`.

---

## 3. Dialogs

Per-dialog details, taken from each `*.Designer.cs` and its `*.cs` file. The rewrite should add
proper default (Enter) and cancel (Esc) buttons; see the shared conventions below.

Source root: `/mnt/d/Projects/GitHub/VortexTracker-CSharp/VortexTracker`. All coordinates are logical px at 96 DPI (`AutoScaleMode.Dpi`, `AutoScaleDimensions 96x96`). Location is relative to the parent container's client area; a GroupBox's client area includes its caption strip, so a child at y=20 sits about 7 px below the caption baseline.

**Shared conventions (apply unless a section says otherwise)**
- Form font: `Microsoft Sans Serif 8.25pt` (PluginManagerForm sets none, so it gets the .NET default, Segoe UI 9pt).
- `ShowInTaskbar=false`. Most dialogs use `FormBorderStyle.FixedToolWindow`: small caption, close box only, not resizable.
- **AcceptButton / CancelButton:** no dialog sets `Form.AcceptButton`. Several forms declare a public field named `CancelButton` (`public Button CancelButton;`). That field hides `Form.CancelButton`, so the designer line `CancelButton = new Button()` creates a control and never wires Esc. As a result, Enter and Esc do nothing by default in every dialog. TurboSoundForm has a key handler for them, but it is not wired.
- **Singleton, hide on close:** most forms are created once in `Program.cs:37-46` and live in `Globals.*`. Their `FormClosing` handler sets `e.Cancel=true` when `CloseReason==UserClosing`, then activates the Owner and calls `Hide()`. The X button therefore hides the form instead of disposing it. On a modal `ShowDialog`, hiding returns `DialogResult.Cancel`.
- **CenterForm():** many forms override `OnVisibleChanged` and re-centre on the Owner (MainForm) each time they are shown: `x = parent.Left + (parent.Width - Width)/2`, and the same for y.
- **`RadioGroup` (custom control, `Controls/RadioGroup.cs:13-175`):** a `GroupBox` that holds a vertical list of auto-sized `RadioButton`s built from `Items`.
  - Layout: 3 px padding. Rows start at `DisplayRectangle.Y + 3`, or at `Y - 3` when the caption is empty.
  - When the next row would pass the bottom it moves to the next column; there is only one column unless `Columns` is set (default 1).
  - `SelectedIndex` checks the matching button. The `Click` event fires when the user checks a button, but not when code sets `SelectedIndex`.
  - The buttons are reachable through `.Buttons[i]`, so code can enable or disable a single item.

---

### OptionsForm
Source: `OptionsForm.Designer.cs:23-2324` (form props `2306-2324`), `OptionsForm.cs:90-2103`, `OptionsForm.resx`.

**Form properties**
- Title: `"Options"`.
- ClientSize: 546×569.
- `FormBorderStyle.FixedDialog`, `MaximizeBox=false`, `MinimizeBox=false`, `StartPosition.CenterParent` (CenterForm also runs on show), `KeyPreview=true`.
- Icon: resx `$this.Icon`. It is byte-identical to `Resources/Icons/VortexTracker.ico` (5 images: 256 PNG, 48, 32, 24, 16). A FixedDialog normally shows no caption icon.
- AcceptButton and CancelButton are not set (see the shared conventions).
- Tab is swallowed: `ProcessDialogKey` returns true for `Keys.Tab` (`OptionsForm.cs:425-433`).

**Top level**

| control | type | text | loc | size | notes |
|---|---|---|---|---|---|
| OptionsTabControl | TabControl | | 0,0 | 546×529 | `Dock=Top`, SelectedIndex=0. Tab pages sit at (4,22), 538×503. The pages set `ImageIndex` 2/5/1/4/6/3, but no ImageList is assigned, so no tab icons appear. |
| OkButton | Button | OK | 368,536 | 75×25 | TabIndex 1 |
| CancelButton | Button | Cancel | 456,536 | 75×25 | TabIndex 2 |
| SaveThemeDialog | SaveFileDialog | | | | DefaultExt `vtt`, Filter `Vortext Tracker Theme (*.vtt)\|*.vtt` (the "Vortext" typo is in the source) |
| LoadThemeDialog | OpenFileDialog | | | | same as SaveThemeDialog |
| TemplateDialog | OpenFileDialog | | | | DefaultExt `vt2`, Filter `VortexTracker 2.0 Module (*.vt2)\|*.vt2\|VortexTracker 1.0 Module (*.txt)\|*.txt'` (stray `'` at the end in the source) |

Tab order, from `OptionsForm.Designer.cs:661-666`: **Main**, **Appearance**, **Chip Emulation**, **Audio**, **HotKeys**, **Compatibility**.

#### Tab 1 "Main" (`CurWinds`), `OptionsForm.Designer.cs:682-932`

| control | type | text | loc | size | default/range | notes |
|---|---|---|---|---|---|---|
| **InterfaceBox** | GroupBox | ` Interface Options ` | 8,8 | 521×209 | | |
| ├ DecNumbersLines | CheckBox | Line Numbers in Pattern, Sample, Ornament in Decimal | 12,27 | 295×17 | | Click |
| ├ DecNumbersNoise | CheckBox | Noise Level in Pattern and Sample in Decimal | 12,52 | 287×17 | | Click |
| ├ HighlightSpeedPosition | CheckBox | Highlight Speed Position for Samples and Ornaments | 12,78 | 287×17 | | Click |
| ├ DisablePatSeparators | CheckBox | Disable Vertical Pattern Separators | 12,103 | 273×17 | | Click; repaints the child windows |
| ├ DisableHintsOpt | CheckBox | Disable Hints in Pattern, Sample and Ornament Editor | 12,129 | 279×17 | | Click |
| ├ DisableCtrlClickOpt | CheckBox | Disable Ctrl+Click and Ctrl+Enter on Sample/Ornament | 12,154 | 279×17 | | Click |
| └ DisableInfoWinOpt | CheckBox | Don't Show Info Window When Track is Loaded | 12,180 | 261×17 | | MouseUp |
| **StartupBox** | GroupBox | ` Startup ` | 8,232 | 252×137 | | |
| ├ WhenVortexStartsLabel | Label | When Vortex Starts: | 12,30 | 93×13 | | |
| ├ StartsAction | ComboBox (DropDownList) | | 12,47 | 221×21 | Items: `Open Template`, `Open Blank Song`, `Do Nothing` | |
| ├ TemplPathLab | Label | Use Template Song: | 12,82 | 91×13 | | |
| ├ TemplateSong | TextBox | | 12,99 | 192×20 | | |
| └ BrowseTemplate | Button | `...` | 206,99 | 25×21 | | Opens TemplateDialog with the title "Startup Template Song" |
| **BackupBox** | GroupBox | ` Backup Options ` | 277,232 | 252×137 | | |
| ├ AutoSaveBackups | CheckBox | Autosave Backups | 12,30 | 145×17 | | MouseUp; enables BackupEveryMins |
| ├ EveryLabel | Label | Every: | 12,66 | 40×13 | | |
| ├ BackupEveryMins | NumericUpDown | | 50,63 | 47×20 | 1..30, value 1 | Enabled only when AutoSaveBackups is checked |
| ├ MinutesLabel | Label | Minutes | 104,66 | 53×13 | | |
| └ BackupFilenameLabel | Label | `Backup Filename: "filename ver 001.vt2"` | 10,103 | 205×13 | | ForeColor `Color.Teal` |
| **FreqTableBox** | GroupBox | ` Frequency Table ` | 8,384 | 252×105 | | |
| ├ FrequencyTableLabel | Label | Default Frequency Table: | 12,30 | 129×13 | | |
| ├ DefaultFreqTableUpDown | NumericUpDown | | 12,55 | 45×20 | 0..100 (Max not set), value 2 | The ValueChanged body is commented out, so changing it does nothing |
| └ TableName | Label | ASM or PSC (1.75 MHz) | 11,83 | 130×13 | | On show: `VTModule.NoteTableNames[DefaultTable]` |
| **AppPriorityBox** | RadioGroup | ` Application Priority ` | 277,384 | 252×100 | Items: `Normal`, `High` | Click; applied live through `SetPriority` |

#### Tab 2 "Appearance" (`ColorThemesTab`), `OptionsForm.Designer.cs:939-1527` (colour swatches are declared at `265-657`)

| control | type | text | loc | size | default/range | notes |
|---|---|---|---|---|---|---|
| **ThemesBox** | GroupBox | ` Color Themes ` | 8,8 | 257×145 | | |
| ├ ColorThemesList | ListBox | | 8,24 | 172×108 | ItemHeight 13 | Selecting a theme applies it live |
| ├ LoadThemeButton | Button | Load | 186,24 | 63×21 | | |
| ├ SaveThemeButton | Button | Save | 186,47 | 63×21 | | |
| ├ CopyThemeButton | Button | Duplicate | 186,70 | 63×21 | | |
| ├ RenameThemeButton | Button | Rename | 186,93 | 63×21 | | |
| └ DeleteThemeButton | Button | Delete | 186,116 | 63×21 | | |
| **FontBox** | GroupBox | ` Font Settings ` | 272,8 | 257×145 | | |
| ├ FontsList | ListBox | | 8,24 | 177×108 | | Filled with the internal fonts (`MainForm.InternalFonts`), skipping "Arrows" and the Bold variants |
| ├ FontSizeUpDown | NumericUpDown | | 192,24 | 45×20 | 12..30, value 12 | |
| ├ FontBoldButton | CheckBox (`Appearance=Button`) | Bold | 192,52 | 45×21 | | Bold font; works as a toggle button |
| ├ PositionsLabel | Label | Positions: | 192,96 | 59×13 | | |
| ├ DecPositionsSize | Button | `-` | 192,115 | 21×21 | | Bold. Decrements `PositionSize` (range 0..5) |
| └ IncPositionsSize | Button | `+` | 216,115 | 21×21 | | Regular weight. Increments `PositionSize` |
| **ThemesOptionsBox** | GroupBox | ` Color Theme Options  ` | 8,160 | 521×337 | | Colour matrix, described below |

**Colour matrix inside ThemesOptionsBox**

Frame and background:
- `TableHeader`: an empty GroupBox at (8,19), 505×30.
- `TableBottom`: an empty GroupBox at (8,48), 505×281.
- Row stripes are Panels `Background1Panel`…`Background11Panel`. Each is 504×25 at x=9, y = row − 3, so y = 56, 80, 104, …, 272. Panel 11 is at (8,304), 505×25.
- Stripe colours alternate `Color.FromArgb(235,235,235)` (odd rows) and `(224,224,224)` (even rows).

Header labels (y=30): `Definition` at x=20, `Current Pattern` at 154, `Next/Prev Pattern` at 278, `Sample/Ornament` at 401.

Column divider lines are 1 px wide "GroupBoxes" (`Seperator1`…`Seperator14`, 1×N, TabStop off):
- Full height (y=51, h=251) at x = 137, 140, 264, 387.
- Header height (y=27, h=19) at x = 137, 140, 264, 387.
- Bottom row (y=307, h=19) at x = 166, 264, 387.

Row labels:
- Positioned at x=20, y = row + 2.
- Bold font, BackColor matching the stripe behind them.
- Labels and swatches are added before the stripe panels, so the stripes draw behind them.

Swatches:
- Every swatch is a `Panel`, 25×18, `BorderStyle.FixedSingle`, `Cursor=Hand`.
- MouseDown opens a `ColorDialog` (`FullOpen`) and applies the colour live.
- Their colours are filled at runtime by `ColorThemes.SetupColorBars`.
- Tooltips come from `OptionsForm.Designer.cs:271-656` and are shown in brackets below.

| row (y) | label | Cur (154) | Cur selected line (186) | Cur highlighted line (218) | Next/Prev (278) | Next/Prev highlighted line (310) | Sam/Orn (401) | Sam/Orn selected line (433) |
|---|---|---|---|---|---|---|---|---|
| 59 | Background | ColBackground [Main Background] | ColSelLineBackground [Selected Line Background] | ColHighlBackground [Highlighted Line Background] | ColOutBackground [Main Background] | ColOutHlBackground [Highlighted Line Background] | ColSamOrnBackground [Main Background] | ColSamOrnSelBackground [Selected Line Background] |
| 83 | Text | ColText [Text (Dots)] | ColSelLineText [Selected Line Text (Dots)] | ColHighlText [Highlighted Text (Dots)] | ColOutText [Text] | – | ColSamOrnText [Sample: Text Color] | ColSamOrnSelText [Sample: Selected Line Text] |
| 107 | Line Numbers | ColLineNum [Line Numbers] | ColSelLineNum [Line Numbers Of Selected Line] | ColHighlLineNum [Line Numbers Of Highlighted Line] | – | – | ColSamOrnLineNum [Line Numbers] | ColSamOrnSelLineNum [Selected Line Numbers] |
| 131 | Envelope | ColEnvelope [Envelope] | ColSelEnvelope [Selected Line Envelope] | – | – | – | – | – |
| 155 | Noise | ColNoise [Noise] | ColSelNoise [Selected Line Noise] | – | – | – | ColSamNoise [Sample: Noise] | ColSamSelNoise [Sample: Selected Line Noise] |
| 179 | Note | ColNote [Note] | ColSelNote [Selected Line Note] | – | – | – | – | – |
| 203 | Note Params | ColNoteParams [Note Params (Sample, Envelope, Ornament, Volume)] | ColSelNoteParams [Selected Line Note Params] | – | – | – | – | – |
| 227 | Note Commands | ColNoteCommands [Special Note Commands] | ColSelNoteCommands [Selected Line Special Note Commands] | – | – | – | – | – |
| 251 | Separators | ColSeparators [Vertical Separators] | – | – | ColOutSeparators [Vertical Separators] | – | ColSamOrnSeparators [Sample/Ornament Separators] | – |
| 275 | Tone Shift | – | – | – | – | – | ColSamOrnTone [Sample/Ornament: Tone Shift] | ColSamOrnSelTone [Sample/Ornament: Selected line Tone Shift] |

Bottom row (y≈307):

| control | type | text | loc | size | notes |
|---|---|---|---|---|---|
| FullScreenBackgroundLabel | Label | Full Screen Background: | 20,310 | 147×13 | Bold, on a 235-grey background |
| ColFullScreenBackground | Panel swatch | | 176,307 | 25×18 | Tooltip "Highlighted Line Background" (sic) |
| WindowThemeLabel | Label | Window Theme: | 288,310 | 99×13 | Bold |
| WinColorsBox | ComboBox (DropDownList) | | 394,306 | 113×21 | Items: `Default`, `Crystaline`, `Yellow`, `Soft`, `Relief`, `Flatlines`, `Light`. Applied live. |

#### Tab 3 "Chip Emulation" (`AYEmu`), `OptionsForm.Designer.cs:1530-1883`

| control | type | text | loc | size | default/range | notes |
|---|---|---|---|---|---|---|
| **ChanMapBox** | RadioGroup | ` Channels Mapping ` | 8,8 | 113×184 | Items: `Mono`, `ABC`, `ACB`, `BAC`, `BCA`, `CAB`, `CBA` | Click; applied live |
| **PanningBox** | GroupBox | ` Panning  ` | 128,8 | 152×113 | | |
| ├ APanLabel / BPanLabel / CPanLabel | Label | A / B / C | 11,25 / 11,54 / 11,83 | 7×13 | | |
| ├ APanTrackBar / BPanTrackBar / CPanTrackBar | TrackBar | | 20,24 / 20,53 / 20,82 | 91×17 | 0..255, TickFrequency 64 | `AutoSize=false`. Applied live. |
| └ APanTextBox / BPanTextBox / CPanTextBox | TextBox | `255` | 113,27 / 113,56 / 113,85 | 26×20 | MaxLength 3 | KeyUp pushes the value to the track bar |
| **SoundChipBox** | RadioGroup | ` Sound Chip ` | 128,128 | 152×64 | Items: `AY-3-8910/12`, `YM2149F` | Click; applied live |
| **SoundEngineBox** | RadioGroup | ` Sound Engine ` | 8,200 | 113×81 | Items: `VT Quality`, `VT Perfomance` (sic), `Ayumi (Best)` | Click |
| **DownsamplingBox** | GroupBox | ` Downsampling ` | 128,200 | 152×81 | | Visible only for VT engines (index < 2) |
| ├ FilterCheckBox | CheckBox | FIR-Filter | 10,20 | 77×17 | | Enabled only when the engine index is 0 |
| ├ FilterNKTrackBar | TrackBar | | 6,43 | 139×17 | 4..9, value 5 | Filter length is 2^value. Enabled only when the engine index is 0. |
| ├ LoLabel | Label | Lo | 7,61 | 26×13 | | |
| └ HiLabel | Label | Hi | 127,61 | 17×13 | | |
| **AyumiDCFiltBox** | GroupBox | ` Ayumi DC Filter ` | 184,280 in the designer; moved to DownsamplingBox's position (128,200) at Load | 152×81 | `Visible=false` | Shown only for the Ayumi engine (index 2) |
| ├ DCOff | RadioButton | Off | 8,20 | 41×17 | | |
| ├ DCAyumi | RadioButton | Ayumi | 8,38 | 49×17 | | |
| ├ DCWbcbz7 | RadioButton | Wbcbz7 | 8,56 | 65×17 | | |
| ├ DCCutOffLab | Label | DC Cutoff: | 74,38 | 60×13 | | Visible only when DCWbcbz7 is checked |
| └ DCCutOffTrackBar | TrackBar | | 70,55 | 77×17 | 3..10 (Max not set), value 5 | Same visibility rule as DCCutOffLab |
| **IntFreqBox** | RadioGroup | ` Default Interrupt Frequency ` | 8,288 | 272×184 | Items: `48.828 Hz (Pentagon 128K)`, `50 Hz (ZX Spectrum / PAL)`, `60 Hz (Atari ST / NTSC)`, `100 Hz (Twice per INT)`, `200 Hz (Atari ST)`, `48 Hz (Non-Fractional BPM)`, `Manual (Hz)` | Stored values in milli-Hz: 48828, 50000, 60000, 100000, 200000, 48000, or manual |
| └ IntFrequencyTextBox | TextBox | | 94,137 | 52×20 | MaxLength 8 | Sits beside the "Manual (Hz)" item |
| **ChipFreqBox** | RadioGroup | ` Default Chip Frequency ` | 288,8 | 241×464 | 22 items, listed below | |
| ChipFreqTextBox | TextBox (child of the tab page) | | 378,445 | 52×20 | MaxLength 7 | Overlays ChipFreqBox next to its last item, "Manual (Hz)" |
| HeardAfterLabel | Label | Some Changes Will be Heard After: | 16,485 | 176×13 | | Visible only while playback is running |
| HeardAfterMSLabel | Label | 2178 ms | 189,485 | 50×13 | | Mirrors TotalLengthValue on the Audio tab |

ChipFreqBox items in order, with the stored Hz value:
`0.894887 MHz (NES NTSC)`=894887, `0.8313035 MHz (NES PAL)`=831303, `1.7734 MHz (ZX Spectrum)`=1773400, `1.75 MHz (Pentagon 128K)`=1750000, `1 MHz (Amstrad CPC)`, `1.5 MHz (Vectrex Console)`, `2 MHz (Atari ST)`, `3.5 MHz`, `1520640 Hz (Natural C/Am for 4th Table) `, `1611062 Hz (Natural C#/A#m for 4th Table)`, `1706861 Hz (Natural D/Bm for 4th Table) `, `1808356 Hz (Natural D#/Cm for 4th Table)`, `1915886 Hz (Natural E/C#m for 4th Table)`, `2029811 Hz (Natural F/Dm for 4th Table)`, `2150510 Hz (Natural F#/D#m for 4th Table)`, `2278386 Hz (Natural G/Em for 4th Table)`, `2413866 Hz (Natural G#/Fm for 4th Table)`, `2557401 Hz (Natural A/F#m for 4th Table)`, `2709472 Hz (Natural A#/Gm for 4th Table)`, `2870586 Hz (Natural B/G#m for 4th Table)`, `3041280 Hz (Natural C/Am for 4th Table) `, `Manual (Hz)`.

Some items keep a trailing space, as in the source. The mapping is in `OptionsForm.cs:670-760`.

#### Tab 4 "Audio" (`WOAPITAB`), `OptionsForm.Designer.cs:1894-2133`

| control | type | text | loc | size | default/range | notes |
|---|---|---|---|---|---|---|
| **SampleRateBox** | RadioGroup | ` Sample Rate ` | 8,8 | 129×196 | Items: `11025 Hz`, `22050 Hz`, `44100 Hz`, `48000 Hz`, `88200 Hz`, `96000 Hz`, `192000 Hz` | `192000` is enabled only for Ayumi |
| **BitRateBox** | RadioGroup | ` Bit Rate  ` | 152,8 | 108×112 | Items: `8 bit`, `16 bit`, `24 bit`, `32 bit` | `8 bit` is disabled for Ayumi. `24 bit` and `32 bit` are enabled only for Ayumi. |
| **ChannelsBox** | RadioGroup | `Channels` | 152,140 | 108×64 | Items: `Mono`, `Stereo` | |
| **BuffersBox** | GroupBox | ` Buffers ` | 277,8 | 252×201 | | |
| ├ BufferLengthLabel | Label | Buffer Length: | 16,32 | 74×13 | | |
| ├ BufferLengthValue | Label | 726 ms | 90,32 | 41×13 | | |
| ├ BufferLengthTrackBar | TrackBar | | 8,48 | 233×33 | 5..2000, value 726, TickFrequency 100 | `AutoSize=false` |
| ├ BufferCountLabel | Label | Number Of Buffers: | 16,104 | 97×13 | | |
| ├ BufferCountValue | Label | 3 | 110,105 | 21×13 | | |
| ├ BufferCountTrackBar | TrackBar | | 8,119 | 233×33 | 2..10 (Max not set), value 3 | |
| ├ TotalLengthLabel | Label | Total Length: | 16,169 | 74×13 | | |
| └ TotalLengthValue | Label | 2178 ms | 88,169 | 52×13 | | Buffer length × buffer count |
| **WaveOutBox** | GroupBox | ` Wave Out Device ` | 8,224 | 252×137 | | |
| ├ WaveOutTextBox | TextBox | Wave Mapper | 16,28 | 217×20 | ReadOnly | At runtime shows "Default Device" or the device name |
| ├ WaveOutDeviceCombo | ComboBox (DropDownList) | | 16,64 | 217×21 | `Visible=false` | Filled by "Get Full List" with `Default Device` followed by the OpenAL device names |
| └ WaveOutGetDeviceListButton | Button | Get Full List | 16,96 | 217×25 | | |
| **MIDIKeyboardBox** | GroupBox | ` MIDI Keyboard  ` | 277,224 | 252×137 | | |
| ├ MIDIDeviceName | TextBox | (None) | 16,28 | 217×20 | `Enabled=false` | At Load: the current MIDI input name |
| ├ MIDIPrevDeviceButton | Button | < Previous Device | 16,64 | 105×25 | | |
| ├ MIDINextDeviceButton | Button | Next Device > | 136,64 | 97×25 | | |
| └ MIDIStopButton | Button | Stop MIDI | 16,96 | 217×25 | `Visible=false` | |
| StopButton | Button | Stop | 472,376 | 55×25 | | Image from resx `StopButton.Image`: a 16×16 PNG that is pixel-identical to `Resources/Images/Stop.png` but not byte-identical. ImageAlign MiddleLeft, TextAlign MiddleRight. It has no Click handler. |

While playback is running, `LockAudioOptions()` (`OptionsForm.cs:848-868`) disables SampleRateBox, BitRateBox, ChannelsBox, BuffersBox and WaveOutBox, and shows the HeardAfter labels.

#### Tab 5 "HotKeys" (`HotKeys`), `OptionsForm.Designer.cs:2138-2177`

| control | type | text | loc | size | notes |
|---|---|---|---|---|---|
| **HotKeysBox** | GroupBox | (empty) | 8,8 | 521×481 | |
| └ HotKeyList | ListView (Details, GridLines) | | 8,14 | 505×459 | TabStop off. Columns: `Name` (240), `HotKey` (240). Rows are built by `HotKeys.InitOptionsHotKeys()`: the hotkey name and its shortcut text. |

To reassign a hotkey, select a row and press the new combination. Bare modifiers, Up/Down, and Left/Right without Ctrl or Alt are ignored. A plain single letter or digit is rejected with the message `Can't assing the "X" key.` (`OptionsForm.cs:1101-1141`).

#### Tab 6 "Compatibility" (`OpMod`), `OptionsForm.Designer.cs:2184-2269`

| control | type | text | loc | size | default/range | notes |
|---|---|---|---|---|---|---|
| **FileAssocBox** | GroupBox | ` File Associations ` | 8,8 | 521×241 | | |
| ├ AllFileAssoc | Button | Check All | 16,19 | 73×23 | | |
| ├ NoneFileAssoc | Button | Uncheck All | 96,19 | 73×23 | | |
| └ FileAssocList | ListView (Details, CheckBoxes, GridLines) | | 16,48 | 489×177 | Columns: `Extension` (65), `Type` (403) | Rows come from `MainForm.FileAssociations`: checked if `[i,0]=="1"`, Text `[i,1]`, sub-item `[i,3]` |
| **SaveHeadBox** | RadioGroup | ` Save With Header ` | 8,264 | 521×88 | Items: `"Vortex Tracker II 2.0 Module:" Where Possible`, `ProTracker 3.x Compilation Of Always`, `Try To Detect` | |
| **FeaturesLevelBox** | RadioGroup | ` Features Level ` | 8,376 | 521×112 | Items: `Pro Tracker 3.5`, `Vortex Tracker II (PT 3.6)`, `Pro Tracker 3.7`, `Try to Detect` | |

**Behaviour**

How it opens:
- It is a modeless singleton. `Options_Execute` toggles `Visible` (`MainForm.cs:2336-2339`, registered at `MainForm.cs:384`).
- Each time it is shown, `OnVisibleChanged` (`OptionsForm.cs:141-414`) refreshes every control from the current settings and snapshots each value into a `_saved*` field.

Live changes: almost every control applies its setting immediately when changed — chip, frequencies, panning, engine, sample rate, bits, buffers, fonts, colours, theme, priority, and so on.

When the Ayumi engine is selected:
- The Ayumi DC filter group replaces the Downsampling group.
- `8 bit` is disabled; `24 bit`, `32 bit` and `192000 Hz` are enabled.

When a VT engine is selected:
- Sample rate is clamped to 96000 or lower, and bit depth to 16 or lower.

**OK** (`OptionsForm.cs:1941-1948`): calls `ApplyFileAssociations()`, then `MainForm.WriteConfig()`, sets `DialogResult=OK`, and hides the form.

**Cancel** (`OptionsForm.cs:1950-2103`):
- Restores every `_saved*` value: interface flags, font, theme, window theme, channel allocation and panning, chip, frequencies, engine, DC settings, features level and header, and priority.
- Audio rate, bits, channels and buffers are restored only if the wave-out thread is not running.
- It then re-lays out the child windows and hides the form.

**Esc**: `FormKeyDown` would click Cancel unless the HotKeys tab is active, but that handler is **not wired** (`OptionsForm.cs:1841`).

---

### TrackInfoForm
Source: `TrackInfoForm.Designer.cs:23-69`, `TrackInfoForm.cs:27-72`.

**Form properties**
- Title: `"Track Info"`. At runtime it is replaced by `vtm.Title`, plus `" by " + vtm.Author` when there is an author.
- ClientSize: 619×490.
- FixedToolWindow, `StartPosition.CenterParent`. `Init()` re-centres the form manually on MainForm.
- **Form BackColor = Black**, so a 10 px black frame shows around the controls.
- AcceptButton and CancelButton are not set.

**Controls**
- `Info`: RichTextBox at (10,10), 599×423, `ReadOnly`, Text "". Filled with RTF from `vtm.Info`.
- `OkButton`: Button `OK` at (10,443), 599×33. Bold `Microsoft Sans Serif 8.25`, BackColor `SystemColors.Control`.

**Behaviour**
- OK sets `DialogResult.OK`. Closing hides the form.
- Opened modally from `ChildForm.TrackInfoTimer_Tick` (`ChildForm.cs:17600-17610`). That runs after a track loads with `VTM.ShowInfo` set, unless "Don't Show Info Window" is checked.
- Also opened from `ChildForm.ViewInfoButton_Click` (`ChildForm.cs:17613-17616`).

---

### TracksManagerForm
Source: `TracksManagerForm.Designer.cs:23-381`, `TracksManagerForm.cs:24-308`.

**Form properties**
- Title: `"Tracks Manager"`.
- ClientSize: 274×377.
- FixedToolWindow, CenterParent (CenterForm also runs on show).
- AcceptButton and CancelButton are not set.

**Controls** (group captions include their padding spaces):
- **Location1Box**: GroupBox ` Location 1 ` at (8,8), 74×113.
  - `L1PatternUpDown`: NumericUpDown at (10,25), 48×20, 0..84.
  - `L1LineUpDown`: (10,53), 48×20, 0..99. On show, Max is set to `MaxPatternLength-1`.
  - `L1ChannelUpDown`: (10,81), 48×20, 0..2.
- `PatternLabel`: `<---  Pattern  --->` at (83,36), 108×13, **Bold**.
- `LineLabel`: `<---    Line    --->` at (83,63), 110×13, Bold.
- `ChannelLabel`: `<--- Channel --->` at (83,94), 110×13, Bold.
- **Location2Box**: GroupBox ` Location 2 ` at (187,8), 78×113.
  - `L2PatternUpDown`: (10,25), 48×20, 0..84.
  - `L2LineUpDown`: (10,53), 48×20, 0..63. On show, Max is set to `MaxPatternLength-1`.
  - `L2ChannelUpDown`: (10,81), 48×20, 0..2.
- **CopyBox**: GroupBox ` Copy ` at (8,138), 81×55.
  - `CopyLeftButton`: `<<` at (4,20), 34×21, Bold.
  - `CopyRightButton`: `>>` at (42,20), 32×21, Bold.
- **MoveBox**: GroupBox ` Move ` at (96,138), 81×55.
  - `MoveLeftButton`: `<<` at (6,20), 32×21, Bold.
  - `MoveRightButton`: `>>` at (42,20), 33×21, Bold.
- **SwapBox**: GroupBox ` Swap ` at (184,138), 81×55.
  - `SwapButton`: `<<  >>` at (16,20), 54×21, Bold.
- **AreaBox**: GroupBox ` Area ` at (8,216), 125×113.
  - `LinesLabel`: `Lines:` at (8,27), 38×13.
  - `LinesUpDown`: (42,25), 47×20, 1..100, value 100. On show, Max and Value are both set to `MaxPatternLength`.
  - `EnvelopeColumn`: CheckBox `Envelope Column` at (10,60), 115×17, unchecked.
  - `NoiseColumn`: CheckBox `Noise Column` at (10,84), 94×17, unchecked.
- **TranspositionBox**: GroupBox ` Transposition ` at (144,216), 121×113.
  - `SemitonesLabel`: `Semitones:` at (10,27), 62×13.
  - `SemitonesUpDown`: (68,25), 41×20, −95..95, value 0.
  - `Location1Button`: `Location 1` at (10,56), 100×21.
  - `Location2Button`: `Location 2` at (10,80), 100×21.
- `CloseButton`: `Close` at (187,340), 77×29.

**Behaviour**
- Opening: a modeless toggle, `TracksManager_Execute` (`MainForm.cs:3416-3419`). The MainForm hides it when the last module window closes (`MainForm.cs:6226-6228`).
- Copy (`>>` copies L1 to L2, `<<` copies L2 to L1) supports undo.
- Move and Swap first ask "This Operation Cannot be Undone. Are You Sure to Continue?" (Yes/No), then clear the undo history.
- Transposition shifts `LinesUpDown` lines from the chosen location by `SemitonesUpDown`.
- Close hides the form.

---

### TurboSoundForm
Source: `TurboSoundForm.Designer.cs:23-56`, `TurboSoundForm.cs:24-74`.

**Form properties**
- Title: `"Select Module for Turbo Sound Mode"`.
- ClientSize: 380×246.
- FixedToolWindow, CenterParent (CenterForm also runs on show).
- AcceptButton and CancelButton are not set. It has no buttons.

**Controls**
- `ListBox1`: ListBox, `Dock=Fill`, (0,0), 380×246, font **Microsoft Sans Serif 9.75pt Bold**.
  - The designer adds placeholder items `Test`, `3231`, `3424`, `12343214`. They are cleared at runtime.

**Behaviour**
- Opened by `JoinTracks_Execute` (`MainForm.cs:6684-6710`). It clears the list and adds each other open module window that has a free TS slot (the items are ChildForm objects, so each shows its `ToString()`). It then calls `ShowDialog()`.
- If the result is OK and an item is selected, the two modules are joined.
- A double-click sets `DialogResult.OK`.
- `ListBox1KeyPress` would make Enter mean OK and Esc mean Cancel, but it is **not wired**.
- `FormCreate`, which adds "2nd soundchip is disabled", is dead code.
- Closing with the X gives Cancel.

---

### ExportWavOptionsForm
Source: `ExportWavOptionsForm.Designer.cs:23-189`, `ExportWavOptionsForm.cs:24-162`.

**Form properties**
- Title: `"Export Options"`.
- ClientSize: 236×366.
- FixedToolWindow, CenterParent (CenterForm also runs on show).
- AcceptButton and CancelButton are not set.

**Controls**
- `SampleRate`: RadioGroup (no caption) at (9,4), 105×148. Items: `22050 Hz`, `44100 Hz`, `48000 Hz`, `88200 Hz`, `96000 Hz`, `192000 Hz`.
- `BitRate`: RadioGroup (no caption) at (122,4), 105×88. Items: `16 bit`, `24 bit`, `32 bit`.
- `Channels`: RadioGroup (no caption) at (122,98), 105×54. Items: `Mono`, `Stereo`.
- `Chip`: RadioGroup (no caption) at (9,158), 218×59. Items: `AY`, `YM`.
- **GroupBox1**: GroupBox with no caption, at (9,222), 218×104.
  - `ExportNumLoops`: Label `Repeat Loop:` at (9,20), 73×13.
  - `LoopRepeats`: NumericUpDown at (82,16), 53×20, 0..10.
  - `TimesLabel`: Label `Times` at (144,20), 37×13.
  - `ExportSelected`: CheckBox `Export Selected Positions` at (9,41), 153×17.
  - `ExportSeparate`: CheckBox `Export Each Channel to Separate File` at (9,61), 200×17.
  - `OpenFolder`: CheckBox `Open Folder` at (9,81), 200×17.
- `CancelButton`: `Cancel` at (65,332), 75×25, TabIndex 5.
- `ExportButton`: `Export` at (152,332), 75×25, TabIndex 6.

**Behaviour**
- On show, the radio groups and LoopRepeats load from the static fields `MainForm.ExportSampleRate`, `ExportBitRate`, `ExportChannels`, `ExportChip` and `ExportRepeats`. All of these default to 0, so the defaults are 22050 Hz, 16 bit, Mono, AY and 0 repeats.
- **Export** writes those five values back and returns OK.
- **Cancel** returns Cancel without storing anything.
- Opened modally from `ChildForm.ExportToWavFile` (`ChildForm.cs:15787-15827`). Before showing, the caller sets `ExportSelected.Checked` to true if any playing window has a multi-position selection.

---

### ExportZXForm
Source: `ExportZXForm.Designer.cs:23-451`, `ExportZXForm.cs:24-193`, `ExportZXForm.resx` (`SourceBox.Text`).

**Form properties**
- Title: `"ZX Spectrum PT3/TS Player Parameters"`.
- ClientSize: 516×322.
- FixedToolWindow, CenterParent (CenterForm also runs on show).
- AcceptButton and CancelButton are not set.

**Controls**
- **ParametersGroup**: GroupBox `Parameters` at (8,8), 225×81.
  - `CompilationAddressLabel`: `Compilation Address (Max)` at (16,16), 131×13.
  - `CompilationAddressValue`: AutoSize Label at (152,16). Shows `"{65536-blockSize:X}):"`.
  - `HexLabel`: `HEX` at (6,35), 32×13.
  - `HexAddressBox`: TextBox at (40,32), 57×20.
  - `DecLabel`: `DEC` at (113,35), 29×13.
  - `DecAddressBox`: TextBox at (144,32), 57×20.
  - `LoopChk`: CheckBox `Disable Loop` at (16,56), 97×17.
- **FormatGroup**: RadioGroup `Format` at (8,96), 225×186. Items: `Hobeta with Player`, `Hobeta without Player`, `.AY-File`, `.SCL-File (Player and Module Separately)`, `.TAP-File (Player and Module Separately)`. Click recalculates the stats.
- **HintsGroup**: GroupBox `Hints` at (239,9), 265×273. It holds pairs of a caption label and a value label; the value labels are AutoSize and blank in the designer.
  - `INIT: CALL` at (16,16), value at (80,16).
  - `PLAY: CALL` at (16,32), value at (85,32).
  - `MUTE: CALL` at (16,48), value at (90,48).
  - `Setup Byte:` at (16,64), value at (81,64). Beside it, `Set Bit 0 to Disable Loop;` at (112,64), 137×13.
  - `Bit 7 is Set After Each Loop.` at (112,80), 147×13.
  - `Current Position Pointer (Word):` at (16,96), value at (174,96).
  - `Player Codes Length:` at (16,112), value at (127,112).
  - `Variables Address:` at (16,128), value at (113,128). Then `; Length:` at (148,128), value at (200,128).
  - `Module Address:` at (16,144), value at (104,144). Then `; Length:` at (148,144), value at (200,144).
  - `Module2 Address:` at (16,159), value at (111,159). Then `; Length:` at (148,159), value at (200,159).
  - `SourceBox`: TextBox at (16,176), 233×89, Multiline, ReadOnly, vertical scroll bar. Text comes from resx `SourceBox.Text`: Z80 usage examples that start with "Classic example (START is player address): LD DE,Module2_Address ;for TS-player / CALL START / EI / LOOP: HALT / CALL START+5 / JR LOOP", followed by "No loop example", "Pointing module address example" and the notes on MUTE (START+8).
- `OkButton`: `OK` at (144,288), 75×25.
- `CancelButton`: `Cancel` at (280,288), 75×25.

**Behaviour**
- On show, HexAddressBox and DecAddressBox load from `ZXCompAddr` (default `0xC000`), then `ShowZXStat()` fills the Hints values as hex. With "Hobeta without Player", most values show `----`.
- Editing either address box updates the other and recalculates the stats.
- OK and Cancel set the matching `DialogResult` and hide the form.
- Opened modally from `SaveForZXMenu_Click` (`MainForm.cs:4196-4250`). The caller then uses `FormatGroup.SelectedIndex` as the save dialog's filter index.

---

### GlobalTransForm
Source: `GlobalTransForm.Designer.cs:23-203`, `GlobalTransForm.cs:24-115`.

**Form properties**
- Title: `"Global Transposition"`.
- ClientSize: 325×147.
- FixedToolWindow, CenterParent (CenterForm also runs on show).
- AcceptButton and CancelButton are not set.

**Controls**
- **GlobalOptionsBox**: GroupBox `Global Options` at (5,5), 172×103.
  - `NumSemitonesLabel`: `Number of Semitones:` at (8,22), 112×13.
  - `NumSemitonesUpDown`: (117,19), 40×20, −95..95, value 0.
  - `WholeModule`: RadioButton `Whole Module` at (8,50), 102×17, **Checked**.
  - `OnlyPatternNum`: RadioButton `Only Pattern Num:` at (8,69), 112×17.
  - `PatternNumUpDown`: (117,67), 40×20, 0..84. On show it is set to the active window's `PatternIndex`.
- **ChannelsToTransposeBox**: GroupBox `Channels to Transpose` at (184,5), 134×134.
  - `ChannelATrack`: CheckBox `Channel A Track` at (10,24), 113×17, Checked.
  - `ChannelBTrack`: `Channel B Track` at (10,50), Checked.
  - `ChannelCTrack`: `Channel C Track` at (10,77), Checked.
  - `EnvelopeTrack`: `Envelope Track` at (10,104), Checked.
- `TransposeButton`: `Transpose` at (5,117), 80×21.
- `CloseButton`: `Close` at (96,117), 80×21.

**Behaviour**
- Transpose does nothing if no module is open, no channel is ticked, or the semitone count is 0.
- With Whole Module selected, it confirms "This Operation Cannot be Undone. Are You Sure You Want to Continue?" (Yes/No), clears the undo history, and transposes every pattern.
- Otherwise it transposes only the chosen pattern, with undo.
- The dialog stays open after Transpose. Close hides it.
- Opening: a modeless toggle, `GlobalTransposition_Execute` (`MainForm.cs:3421-3424`). The MainForm hides it when the last window closes. `ChildForm.cs:14851` keeps PatternNumUpDown in sync with the current pattern.

---

### ToggleSamplesForm
Source: `ToggleSamplesForm.Designer.cs:23-42`, `ToggleSamplesForm.cs:24-135`.

**Form properties**
- Title: `"Toggle Samples"`.
- Designer ClientSize: 192×178. Load resizes it to `(4*40+4, 8*(cb.Height+8)+8)`, which is 164×264 with the default 24 px CheckBox height.
- FixedToolWindow, CenterParent (CenterForm also runs on show).
- AcceptButton and CancelButton are not set.

**Controls**
- The designer defines none. `ToggleSamplesForm_Load` builds 31 CheckBoxes `ToglSam[1..31]`:
  - Each is 32 px wide, `Text = VTModule.SampToStr(i)` (`1`…`9`, `A`…`F`, then `G`…`V`), and checked by default.
  - Grid: x starts at 8 and adds 40 per column; y starts at 8 and adds `Height+8` per row.
  - Each column holds 8 boxes: column 1 is 1–8, column 2 is 9–16, column 3 is 17–24, column 4 is 25–31.

**Behaviour**
- On show, `CheckUsedSamples()` enables only the samples that are used in the current module's position list. All others are disabled.
- Clicking a box sets `VTM.Samples[i].Enabled` live, which mutes or unmutes that sample.
- There are no OK or Cancel buttons; the X hides the form.
- Opening: a modeless toggle, `ToggleSamples_Execute` (`MainForm.cs:3411-3414`). It is refreshed from `ChildForm.cs:16740` and `ChildForm.cs:16802`.

---

### UnloopForm
Source: `UnloopForm.Designer.cs:23-105`, `UnloopForm.cs:21-57`.

**Form properties**
- **Title: none.** No `Text` is set, so the caption is empty.
- ClientSize: 209×176.
- FixedToolWindow. **StartPosition is not set**, so it defaults to `WindowsDefaultLocation`, and no CenterForm runs.
- AcceptButton and CancelButton are not set.

**Controls**
- `InfoLabel`: `Enter Unloop Count.\r\n0 - for Unloop Till the End of Sample.` (two lines) at (16,16), 181×26.
- `Label2`: `Count:` at (12,67), 51×13, **Bold**.
- `UnloopUpDown`: NumericUpDown at (60,64), 46×20, 0..100 (defaults), value 0.
- `CalcSlides`: CheckBox `Calculate Slides` at (16,96), 115×21, unchecked.
- `CancelButton`: `Cancel` at (12,136), 73×25, TabIndex 3.
- `OkButton`: `OK` at (124,136), 73×25, TabIndex 4.

**Behaviour**
- OK returns OK; Cancel returns Cancel.
- The caller reads `UnloopUpDown.Value`, where 0 means until the end of the sample, and `CalcSlides.Checked`.
- A per-use instance: `using (new UnloopForm()) ShowDialog(MainForm)`, from the sample editor's Unloop button (`ChildForm.cs:15191-15198`; the button is wired at `ChildForm.Designer.cs:1169`).
- A digits-only KeyPress handler exists but is not wired.

---

### FxmParamsForm
Source: `FxmParamsForm.Designer.cs:23-198`, `FxmParamsForm.cs:24-152`.

**Form properties**
- Title: `"FXM Importer Parameters"`.
- ClientSize: 257×174.
- FixedToolWindow, CenterParent.
- AcceptButton and CancelButton are not set.

**Controls**

Two columns of a label above a 105×20 TextBox. Labels are at y = 8, 48, 88; boxes at y = 24, 64, 104.

| left column (x=16) | right column (x=136) |
|---|---|
| `Length:` → LengthBox | `Pattern Size:` → PatternSizeBox |
| `Loop Interrupt:` → LoopInterruptBox | `Global Transpose:` → GlobalTransposeBox |
| `Initial Tempo:` → InitialTempoBox | `AmadAndSix:` → AmadAndSixBox |

Buttons:
- `StartButton`: `Start Conversion` at (16,136), 105×25.
- `DefaultButton`: `Default` at (136,136), 105×25. Its click handler is empty.

**Behaviour**
- On Load and on each text change, `CheckAll()` enables Start Conversion only when all of these hold:
  - Length is 1..2167500.
  - 0 ≤ LoopInterrupt < Length.
  - Tempo is 1..255.
  - PatternSize is 1..`MaxPatternLength`.
  - Transpose is −95..95.
  - AmadAndSix is one of {0, 1, 3, 7, 15, 31}.
- Start sets OK.
- A per-use instance from `MainForm.OnFXMDialog` (`MainForm.cs:646-667`). The six boxes are pre-filled from `FxmParamsEventArgs` and read back on OK.
- It is triggered by `EventType.FXMDialog` (`MainForm.cs:7222`) during FXM import.

---

### PluginManagerForm
Source: `PluginManagerForm.Designer.cs:23-114`, `PluginManagerForm.cs:32-206`, `PluginManagerForm.resx`.

**Form properties**
- Title: `"Plugin Manager"`.
- ClientSize: 544×358.
- **FormBorderStyle is not set, so it is Sizable.** Maximize and Minimize boxes are present (defaults). `StartPosition.CenterScreen`, but CenterForm re-centres it on MainForm when shown.
- ShowInTaskbar is the default (true).
- Font is the default (Segoe UI 9).
- Icon: resx `$this.Icon`. It is byte-identical to `Resources/Icons/PluginManager.ico` (one 16×16 image).
- AcceptButton and CancelButton are not set.

**Controls**
- `PluginsListView`: `MyListView`, a custom ListView subclass (`Controls/MyListView.cs`) that suppresses check toggling on double-click.
  - `Dock=Fill`, Details view, `CheckBoxes`, `FullRowSelect`, `GridLines`, `MultiSelect=false`, `HeaderStyle=Nonclickable`, `AllowColumnReorder`, `LabelWrap=false`.
  - Columns: `Name` (134), `Version` (default 60), `Author` (88), `Description` (247).
- `statusStrip1`: StatusStrip at the bottom, 544×22, grip visible.
  - It holds `InfoLabel`: ToolStripStatusLabel `Double-Click a Plugin to Configure`.

**Behaviour**
- On show, the list is filled from `PluginManager.PluginWrappers`: name, version, author and description, with the check box showing `IsEnabled`.
- Checking a row activates the plugin. On failure the box is unchecked and an error MessageBox titled "Plugin Error" appears. Unchecking a row unloads the plugin.
- Every check change writes `[PluginN] Name/Enabled` to the INI file. Closing also writes it.
- Double-clicking a row opens the plugin's own settings form. If the plugin is not enabled, it shows "The Plugin Must be Enabled Before it Can be Configured." instead.
- Column widths scale proportionally when the form is resized.
- Opening: a modeless toggle, `PluginManager_Execute` (`MainForm.cs:3426-3429`).

---

### ProgressBarForm
Source: `ProgressBarForm.Designer.cs:23-71`, `ProgressBarForm.cs:24-49`.

**Form properties**
- **Title: none in the designer.** At runtime it is set to `progressArgs.Text`.
- ClientSize: 393×63.
- FixedToolWindow, CenterParent (CenterForm also runs on show). `KeyPreview=true`, but there is no key handler.
- AcceptButton and CancelButton are not set.

**Controls**
- `ExportProgress`: ProgressBar at (16,16), 360×33, `Step=1`, designer `Value=100` (range 0..100).
- `ExportActions` and `StopExport` are Panels at (0,0), 200×100, with StopExport nested inside ExportActions. They are **never added to the form**: dead leftovers from a Stop button.

**Behaviour**
- Modeless and driven by `EventType.ProgressBar` (`MainForm.cs:7231-7253`):
  - `Initialize` sets Text, Minimum, Maximum, Step and Value, then calls `Show(MainForm)`.
  - `Update` sets Value.
  - `Complete` calls `Hide()`.
- There is no cancel or stop control.

---

### AboutForm
Source: `AboutForm.Designer.cs:23-129`, `AboutForm.cs:30-63`, `AboutForm.resx` (`AboutText.Text`).

**Form properties**
- Title: `"About Vortex Tracker III"`.
- ClientSize: 354×478.
- FixedToolWindow, CenterParent.
- AcceptButton and CancelButton are not set.

**Controls**
- **Panel1**: Panel at (8,8), 338×424, BackColor `SystemColors.Control`.
  - `ProgramIcon`: PictureBox at (41,9), 256×93, default SizeMode Normal. Designer `InitialImage = Properties.Resources.Vortex3`. The constructor sets `Image` from the embedded resource `VortexTracker.Resources.Images.Vortex3.png`, which is **`Resources/Images/Vortex3.png`** (256×93 RGBA, an exact fit).
  - `MyProductName`: Label at (9,64), 264×13, TopCenter. Text = `Application.ProductName`.
  - `Version`: Label at (8,80), 265×13, TopCenter. Text = `MainForm.HalfVersString`.
  - `AboutText`: TextBox at (13,119), 312×257, Multiline, ReadOnly, **Enabled=false** (greyed text), no border, BackColor Control.
    - Text from resx `AboutText.Text`; tabs are shown as `\t`:
      ```
      - Copyright (c) 2000-2009 S.V. Bulba
      - Thanks to Roman Scherbakov for idea and graphics
      - Thanks to Shiru Otaku for OrGen plug-in
      - Thanks to Denis Seleznev for icons
      - Thanks to MmcM, nq, bfox, mr287cc, Oisee, Flexx
      - (c) Oisee (Siril/4D) 2010
      \t- Natural 4th table added, control improvement, MIDI
      - Ayumi Engine:
      \t- Author: Peter Sovietov (True Grue)
      \t- Vortex Tracker adaptation by Ivan Pirog (Flexx)
      \t- Sound improvements by Artem Vasilev (wbcbz7)
      - (c) Ivan Pirog (Flexx/Enhancers) 2017-2021
      \t- Version 1.5 - 2.6
      - (c) Dexus (Volutar) 2022-2026
      \t- Version 2.6.1
      - (c) Ben Baker (Rusty Pixels) 2020-2026
      \t- C# Port: Version 3.0+
      - Thanks to Richard Faulkner for updates and code fixes
      - Thanks to Zingot for the new logo
      ```
  - `BuildDateLabel`: Label at (9,395), 252×19. Text = `"Date of build: {MainForm.BuildDateTime} UTC"`.
- `OkButton`: `OK` at (8,438), 338×33, **Bold**, ForeColor Black.

**Behaviour**
- OK returns OK. Closing hides the form.
- A per-use instance: `using (new AboutForm()) ShowDialog(this)` from `HelpAbout_Execute` (`MainForm.cs:1773-1777`, registered at `MainForm.cs:435`).

---

## 4. Toolbar, menu and tab icon asset map (`app/ui/images/`)

`Resources/Icons/N.png` holds the clean 16×16 originals of `MainForm.ImageList1`.

I decoded the ImageListStreamer in `MainForm.resx` (54 images, 16×16, 32bpp; `MSFt` RLE + `IL`
header + BMP, 4 per row). Its images are **the same** as Icons/0..53: 44 of them are
pixel-identical. In 10 (0-4, 7, 8, 21, 44, 53) only semi-transparent edge pixels differ, because
the ImageList stores them premultiplied or blended. So nothing exists only in the resx.

ChildForm's `ImageList1` (8×8) is `Close_Disabled.png` and `Close.png`, pixel-identical to
`Resources/Images`. `PluginManagerButton.Image` is pixel-identical to Icons/53. OptionsForm's
`StopButton.Image` is pixel-identical to Images/Stop.png. All the `$this.Icon` entries are
`VortexTracker.ico`, except PluginManagerForm, which uses `PluginManager.ico`.

| new file | original | used for |
|---|---|---|
| menu-cut.png | Icons/0 | Edit→Cut |
| menu-copy.png | Icons/1 | Edit→Copy |
| menu-paste.png | Icons/2 | Edit→Paste |
| toolbar-undo.png | Icons/3 | Undo (toolbar, menus) |
| toolbar-redo.png | Icons/4 | Redo |
| toolbar-new.png | Icons/6 | New, New Turbo Sound, New TS 3 |
| toolbar-open.png | Icons/7 | Open |
| toolbar-save.png | Icons/8 | Save |
| toolbar-play.png | Icons/18 | Play/Stop (idle), Play From Line |
| toolbar-stop.png | Icons/20 | Play/Stop (while playing), Stop |
| toolbar-options.png | Icons/21 | Options button/menu, Options tab |
| tab-patterns.png | Icons/29 | Patterns tab |
| tab-ornaments.png | Icons/30 | Ornaments tab |
| tab-samples.png | Icons/31 | Samples tab, Toggle Samples (toolbar and menus) |
| toolbar-global-transposition.png | Icons/36 | Global Transposition |
| toolbar-loop.png | Icons/37 | Toggle Looping |
| toolbar-play-from-start.png | Icons/38 | Play From Start |
| toolbar-loop-all.png | Icons/39 | Toggle Looping All |
| toolbar-play-pattern.png | Icons/40 | Play Pattern |
| toolbar-play-pattern-from-start.png | Icons/41 | Play Pattern From Start |
| toolbar-tracks-manager.png | Icons/42 | Tracks Manager |
| tab-info.png | Icons/43 | Info tab |
| menu-copy-to.png | Icons/44 | Copy to OpenMPT/Renoise/FamiTracker |
| browser-drive.png | Icons/45 | DriveSelect drive |
| browser-home.png | Icons/46 | DriveSelect Samples/Ornaments home |
| browser-quick-access.png | Icons/47 | DriveSelect user folder |
| browser-rename.png | Icons/48 | FileBrowserPopup Rename |
| browser-set-user-folder.png | Icons/49 | Set as User Folder |
| browser-new-folder.png | Icons/50 | New Folder |
| browser-delete.png | Icons/51 | Delete |
| browser-save-instrument.png | Icons/52 | Save sample/ornament here |
| toolbar-plugin-manager.png | Icons/53 (= resx PluginManagerButton.Image) | Plugin Manager |
| join-disconnect.png | Images/Close.png (= ChildForm ImageList1[1]) | Join disconnect × (joined) |
| join-disconnect-disabled.png | Images/Close_Disabled.png (= ImageList1[0]) | Join disconnect × (not joined) |
| options-stop.png | Images/Stop.png (= OptionsForm resx StopButton.Image) | OptionsForm Audio tab stop button |
| about-logo.png | Images/Vortex3.png (256×93) | AboutForm logo |
| vu-bar1.png, vu-bar2.png, vu-bar3.png | Images/Bar1..3.png (32×256) | pattern-area VU/spectrum bar textures |
| app-icon.png | Icons/VortexTracker.png (2048×2048) | app icon |
| app-icon.ico | Icons/VortexTracker.ico (5 sizes, 16..256) | window icon (= every resx `$this.Icon`) |
| plugin-manager.ico | Icons/PluginManager.ico (16×16) | PluginManagerForm icon |

Not copied because nothing in the UI references them: Icons/5 (black ×), 9-17 (print preview,
find, print, tile and cascade), 19 (pause), 22-28 (help, arrows, docs), 32-35 (record, red ×,
▼, VU). OptionsForm's tab pages set ImageIndex 1-6, but it has no ImageList, so no icons show.

---

## 5. Fonts

| use | font | size / style | source |
|---|---|---|---|
| Pattern, Sample and Ornament editors (`EditorFont`) | INI `TrackFontName`, default **Consolas**. Fallbacks: Consolas → Courier New; if the font is "invalid", Consolas → Lucida Console → Courier New. | INI `TrackFontSize`, **default 16** (17, 18 or 20 on tall screens on first start), **minimum 12**. Bold only if INI `TrackFontBold`; the default is **Regular**. | `MainForm.cs:3786-3895`. The pre-INI init uses Consolas 15 Bold (`MainForm.cs:2122-2125`). |
| Sample/Ornament test line (`TestLineFont`) | **Consolas** | 15pt **Bold** | `MainForm.cs:2125` |
| Position strip | Microsoft Sans Serif | Bold, 8/10/**12**/14/16/18 by PositionSize (default 2 → 12) | `ChildForm.cs:9940-9990` |
| Position, loop and sample markers | **Arrows** (custom font, glyphs `0`=▲, `1`=▼, `2`=●, `3`=small ▲, `4`=small ▼) | same as PosArrowSize, 5..12 | `ChildForm.cs:10090-10115`, `Samples.cs:131` |
| Sample/Ornament thumbnail labels | Microsoft Sans Serif | 9 Bold | `ChildForm.Designer.cs:987` |
| File browser | Arial | clamp(EditorFont−9, 10, 12); bold for `[dirs]` | `FileBrowser.cs:67`, `ChildForm.cs:1469` |
| Track info | Courier New | 12 | `ChildForm.Designer.cs:1788` |
| UI | Microsoft Sans Serif 8.25 (forms); Segoe UI 9 (menus, toolbar, status bar, default) | | §0 |

The font list in Options→Appearance comes from the `InternalFonts` table
(`MainForm.cs:144-178`) plus installed monospace fonts. Every internal font is offered in Bold
and Regular.

`Resources/Fonts/Fonts.zip` holds 24 TrueType (.ttf) files, all outline fonts with no bitmap
.fon files. `Fonts.txt` holds only a build timestamp, so the licences below come from each
font's `name` table (copyright, licence and URL records). I extracted them to
`app/resources/fonts/`, putting anything that is **not clearly redistributable** under
`restricted/`.

| file | family | licence (from the name table) | location |
|---|---|---|---|
| Arrows.ttf | Arrows | © 2018 Ivan Pirog. Part of Vortex Tracker II, which is GPL; no separate licence. | fonts/ |
| Consola Mono.ttf, Consola Mono Bold.ttf | Consola Mono | **SIL OFL 1.1**, © 2013 wmk69. An open Consolas look-alike. | fonts/ |
| Droid Sans Mono.ttf | Droid Sans Mono | **Apache 2.0**, Google/Ascender | fonts/ |
| Hack Regular.ttf, Hack Bold.ttf | Hack | **MIT + Bitstream Vera licence** | fonts/ |
| Liberation Mono.ttf, Liberation Mono Bold.ttf | Liberation Mono | **SIL OFL 1.1**, Red Hat/Google | fonts/ |
| Roboto Mono.ttf, Roboto Mono Bold.ttf | Roboto Mono | **Apache 2.0**, Google | fonts/ |
| Share Tech Mono.ttf | Share Tech Mono | **SIL OFL 1.1**, Carrois | fonts/ |
| ZX Spectrum.ttf | ZX Spectrum | "healthware" freeware, Darko Stanicic (glyph design © Sinclair/Amstrad) | fonts/ |
| Consolas.ttf, Consolas Bold.ttf | Consolas | **Microsoft EULA, proprietary.** Version 0.90, 2004. **The default pattern font.** | restricted/ |
| Courier New.ttf, Courier New Bold.ttf | Courier New | **Microsoft/Monotype, proprietary** | restricted/ |
| Segoe VT.ttf | Segoe VT (a Segoe UI Mono derivative) | Microsoft/Ascender, licensed for XNA games only | restricted/ |
| Etelka Monospace Pro(.ttf / Bold) | Etelka Monospace Pro | **Commercial**, Storm Type. This is a MyFonts webfont-kit build. | restricted/ |
| CQ Mono.ttf | CQ Mono | Chequered Ink, "All Rights Reserved"; licence terms at http://chequered.ink/font-license/ | restricted/ |
| ProTracker2.ttf | ProTracker2 | FontStruct **Non-Commercial** licence, olly_bfox 2018 | restricted/ |
| JackInput.ttf | JackInput | **unknown** (Fontographer 1995 build, no licence record) | restricted/ |
| ProFontWindows.ttf | ProFontWindows | "ProFont Distribution 2.2". No licence record; ProFont is usually distributed freely (MIT-style). | restricted/ |
| Kongtext Regular.ttf | Kongtext | © 2003 codeman38, no licence record | restricted/ |

**Recommendation:** ship **Consola Mono** (OFL) as the default pattern font in place of Consolas,
together with Arrows, and use only the `fonts/` set. Keep `restricted/` out of the repository and
release builds unless the licences are cleared.

---

## 6. Colours

### 6.1 Theme colours (`ColorThemes.cs:20-58, 111-140`)

Each theme is 36 colours in `ThemeColor` order. 27 built-in themes exist; INI `ColorThemeName`
selects one, default **"Default"**. In the stored hex, the format is `RRGGBB`
(`StringToColor` = `Color.FromArgb(0xFF000000 | hex)`).

| idx | name | Default | FruityLoops (screenshots) |
|---|---|---|---|
| 0 | Background | FFFFFF | 34444E |
| 1 | SelLineBackground | 4256A2 | 29363D |
| 2 | HighlBackground | EFEFEF | 3D4E59 |
| 3 | OutBackground | FFFFFF | 3A4853 |
| 4 | OutHlBackground | F5F5F5 | 3E4F5D |
| 5 | Text | 7D7D88 | 4D565B |
| 6 | SelLineText | 798EAB | CFDEEA |
| 7 | HighlText | 54545C | 808082 |
| 8 | OutText | 8D8D95 | 607783 |
| 9 | LineNum | 454455 | 7CA0AA |
| 10 | SelLineNum | ECEDD1 | 98B4BC |
| 11 | HighlLineNum | 414050 | 6F97A2 |
| 12 | Envelope | 515A6F | 8590AE |
| 13 | SelEnvelope | FFFED9 | 778BB1 |
| 14 | Noise | 477C80 | 8C98BB |
| 15 | SelNoise | FFFED9 | 778BB1 |
| 16 | Note | 1F1C65 | C6C8CB |
| 17 | SelNote | FFFED9 | D8E8F1 |
| 18 | NoteParams | 5A5E74 | 77808A |
| 19 | SelNoteParams | FFFED9 | B997AC |
| 20 | NoteCommands | 536B71 | 5C6E70 |
| 21 | SelNoteCommands | FFFED9 | A1CBB2 |
| 22 | Separators | 8E8E9F | 5F686D |
| 23 | OutSeparators | 8E8E9F | 5F686D |
| 24 | SamOrnBackground | FEFFFA | 34444E |
| 25 | SamOrnSelBackground | 4256A2 | 526878 |
| 26 | SamOrnText | 766A66 | 8DACB4 |
| 27 | SamOrnSelText | 6D7484 | CFDEEA |
| 28 | SamOrnLineNum | 5C4845 | 7CA0AA |
| 29 | SamOrnSelLineNum | FFFED9 | B9D0D0 |
| 30 | SamNoise | 766A66 | 6B799F |
| 31 | SamSelNoise | 515A6F | 7A8CAD |
| 32 | SamOrnSeparators | 92929A | 5F686D |
| 33 | SamOrnTone | 766A66 | 848C95 |
| 34 | SamOrnSelTone | 515A6F | C3A6B8 |
| 35 | FullScreenBackground | 221C1C | 34444E |

Where the theme colours reach the UI chrome:
- MDI background = FullScreenBackground.
- Tracks, Samples and Ornaments editors' BackColor = Background (Samples and Ornaments then fill
  with SamOrnBackground).
- File browsers and drive combos = SamOrnBackground.
- Thumbnail strips = SamOrnBackground and SamOrnSelBackground.

Everything else is system grey.

### 6.2 Position strip palette (`ColorThemes.GridColors`, `ColorThemes.cs:157-160`)

| idx | menu name | hex | text |
|---|---|---|---|
| 0 | Default (White) | FFFFFF | black |
| 1 | Red | BA2525 | white |
| 2 | Green | 30833A | white |
| 3 | Blue | 3E4895 | white |
| 4 | Maroon | A55829 | white |
| 5 | Purple | 994891 | white |
| 6 | Gray | 727272 | white |
| 7 | Teal | 0E8C8F | white |
| 8 | (Black; no menu item) | 000000 | white |
| 9 | Light1 | FF8C8C | black |
| 10 | Light2 | FFCDCD | black |
| 11 | Light3 | FAFFFF | black |
| 12 | Light4 | B7FFB9 | black |
| 13 | Light5 | C6C6FF | black |

Fixed strip colours:
- Selected cell **#062142** with white text.
- Loop marker **#A40D0D** on light cells.
- Grid lines **#C0C0C0**.

The screenshot uses Light2 (pink), Light4 (green) and Light5 (lavender).

### 6.3 Thumbnail-strip constants (`ChildForm.cs:17776-17986`)

- `Cols[pal][0..2]`: dark backgrounds use A0A0A0, 808080, E0E0E0; light backgrounds use
  808080, A0A0A0, 303030.
- Noise dot #40A0FF; envelope dot #60FF60; usage dot red (#FF0000).
- `NoteCol` (12 semitones, dark background): F8F8F8, FF0000, FFC000, 0050FF, 08B000, FF8000,
  909090, 8000FF, 00E080, 00B0FF, A0E000, FF40A0. Light-background variant: 000000, FF0000,
  FFC000, 0060FF, 10C000, FF8000, 909090, 8000FF, 00F090, 00B0FF, B0E000, FF00D0.
- `OctCol` (octave −4..+4, dark background): A0A0A0, 507090, 406080, 304050, 000000, 504030,
  806040, 907050, A0A0A0. Light background: 404040, A09060, C0A080, D0C0B0, 000000, B0C0D0,
  80A0C0, 6090A0, 404040.

### 6.4 System chrome

Form and tab face #F0F0F0. Thumbnail label band #F0F0F0. TextBox, ListBox and test line
background white. Info RichTextBox #FFFBF0. Menus and toolbar use the WinForms Professional
renderer, which looks near-white with a light-blue hover (#CCE8FF/#99D1FF on Windows 10+).

---

## 7. Open points I could not settle

- **PatternLenUpDown minimum:** the designer sets no minimum (0). The code only sets Maximum 256.
  The pattern length is validated elsewhere; 1 is probably the effective minimum.
- **Screenshot theme:** the dark theme is inferred to be FruityLoops by colour matching, not
  confirmed.
- **Fonts after the DPI change:** the screenshots look like Segoe UI for the menus and status
  bar and MS Sans Serif for the song-window controls, which matches the code. The C# port's
  font inheritance for MDI children was not verified at runtime.
- **Shortcut display:** the original menus show none. The bindings in §1.2 are the HotKeys
  defaults. The bracketed Ctrl+N/O/S/W/X/C/V ones come from the UIAction table and were not
  confirmed as dispatched in the C# port. They are standard, so use them.
