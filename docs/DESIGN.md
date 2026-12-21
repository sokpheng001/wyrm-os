<!--
  Project: Wyrm OS
  Date: 2026-12-18
  Authors: kwan, oda, sokpheng001
-->

# Wyrm OS — Desktop design

The look the desktop is built to, approved by the project owner on 2026-12-18. It can still
change: any change to the look is shown to the owner as a mock-up first and recorded here.

## Layout

- **Top bar**, floating a little in from the screen's edges: the Wyrm OS mark, the active
  app's menus, a badge that says the AI runs on this machine (and whether the network is
  off), a light/dark switch, the date and the time.
- **Windows** with a title bar (close, minimise, maximise on the left, the title centred).
  Inside a window, content sits on its own lighter panes so text stays readable on glass.
- **Permission requests** appear as a small window of their own ("HELLO.BIN wants to read
  your files": Deny / Allow once), so the user always sees what a program asks for.
- **Dock** at the bottom: the **Ask or search** field on the left (Space opens it), then the
  apps, a mark under each open app, and a **+** that opens the dock's settings.

## Customization

| Setting | Choices |
|---|---|
| Mode | Light, Dark, By time of day |
| Corners | Square, Soft, Round (default), Extra round; one setting for windows, dock, bars and buttons |
| Glass | From frosted to clear (default: mostly clear) |
| Accent colour | Blue (default), green, orange, violet, pink |
| Font | Wyrm Sans (default), Wyrm Rounded, Wyrm Serif, Wyrm Simple, or a font the user adds |
| Dock | Apps added, removed and reordered; position left, bottom or right; icon size; hidden until the pointer reaches it; ask field shown or not |
| Wallpaper | Photos, living scenes, video (later); follow the time of day; pause on battery or when covered; a still image when "Reduce motion" is on |

Corner radii in pixels (window / inner pane / small control / top bar / dock):
Square 6/4/4/6/8, Soft 12/8/6/10/16, Round 22/14/9/14/26, Extra round 32/20/14/19/34.

## Glass

Panels are see-through over the wallpaper, with a thin bright edge and a highlight along
their top edge. Light mode: white glass at about 26 % opacity; dark mode: navy glass at
about 30 %. The blur is cheap on purpose, for drawing without a graphics card: the
wallpaper is blurred once when it is set (and again only when it changes), and a panel
shows the matching part of that blurred copy, tinted. Live blur of moving content comes
only with graphics-card support.

## Typography

Our own fonts, approved by the owner on 2026-12-21 (font samples: the canvas "Wyrm OS font
samples"). Inspired by the ideas of Apple's type system (a system sans, a rounded version
and a reading serif, with tall lowercase letters, open shapes and two weights), never
copied from it. Every family is drawn from one set of letter skeletons, stored as lines and
curves and drawn with smooth edges at any size; each family is a few kilobytes.

| Family | Look | Used for |
|---|---|---|
| Wyrm Sans | Bowls slightly squared like the app icons, flat stroke ends | The system: menus, titles, buttons (default) |
| Wyrm Rounded | The same letters with round stroke ends | The dock, widgets, the clock |
| Wyrm Serif | Round bowls with fine serifs | Reading: notes, documents, help |
| Wyrm Simple | Pure circles and straight lines, a light even stroke, a one-storey a | A plain choice for any of the above |

- Each family has Regular and Bold, letters spaced to their own width for the desktop,
  and a fixed-width version for the console and terminal.
- Details: a two-storey **a** (one-storey in Wyrm Simple and as an option) and a slashed
  **zero** (dotted or plain as options), so O and 0, I, l and 1 never look alike.
- The pixel font stays for small sizes (scale 1 and 2) and for the boot screens.
- **Adding fonts:** the user can add other fonts (TrueType and OpenType files). They are
  read and checked by a separate program with no other permissions before the desktop
  uses them, because font files are a common way to attack a system.
- **Our fonts as downloads:** the four families are also built as ordinary font files
  (.ttf) that anyone can download and install on other systems (macOS, Windows, Linux) or
  use on websites and in designs for Wyrm OS. They are shared under the SIL Open Font
  License 1.1 (chosen by the owner): free to use, share and change, but not sold on their
  own, and changed versions may not keep the Wyrm names.

## Icons

Our own icon set, drawn for Wyrm OS: rounded squares with a soft colour fade from top to
bottom, a light top edge, and one simple white symbol each (Files: a folder; Terminal: a
prompt; Text editor: lines of text; Notes: a pencil; Ask the AI: a sparkle; Settings: a
gear). Inspired by the rounded style of other desktops, never copied from them.

## Wallpapers

1. Photos, blurred once for the glass.
2. Living scenes drawn by Wyrm OS itself (dusk hills, northern lights, slow sea, night
   city): slow movement at a low frame rate, paused on battery, when windows cover the
   screen, or when "Reduce motion" is on. All scenes are our own.
3. Video wallpapers, once Wyrm OS can decode video (AV1) and use the graphics card.

## Mock-ups

The approved mock-ups (rows "Clear glass" and "Moving wallpapers", with the dock settings)
are in the owner's design canvas. The code is the reference once a part is built; this
file records the decisions.
