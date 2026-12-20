# Orbit Design

**Status:** Approved direction for Phase 0.1 foundation

Orbit is an independent native file manager for Seyrix-Linux. Its interface takes cues from the clarity and polish of macOS while retaining a distinct Seyrix identity, original layouts, and original assets. It does not reproduce Finder or use proprietary assets.

## Approved interface

- macOS-inspired window styling with a collapsible sidebar.
- Breadcrumb navigation that can switch to editable path entry.
- Grid, list, and column views.
- Tabs along the top of the window.
- Optional dual-pane mode.
- Spacebar previews and an optional preview side panel.
- Selective glass materials.
- Multicolored folder icons.
- Semantic icons for recognized folder names, specific filenames, file extensions, and special filesystem locations.
- Original SVG artwork for Orbit's semantic icons, including multicolored folder variants.
- User-defined icon overrides, followed by MIME-type and system icon theme fallbacks.
- Data-driven icon resolution with cached lookup and lazy thumbnail generation.
- Symlink and filesystem status overlays that remain distinguishable without color alone.
- System-controlled light and dark appearance.
- Subtle, fast animations and balanced interface density.

## Seyrix Cosmic palette

| Token | Color | Use |
|---|---|---|
| Void | `#000000` | Deep dark surfaces |
| Dark Matter | `#101014` | Dark window surfaces |
| Graphite | `#242429` | Raised dark surfaces |
| Stardust | `#85858D` | Secondary text and quiet borders |
| Lunar | `#E5E5EA` | Light surfaces and text on dark |
| Photon | `#FFFFFF` | Bright surfaces and text |
| Cosmic Blue | `#548BD4` | Accent, focus, and selection |

The neutral system palette is the base. Cosmic Blue is reserved for interaction and selection. Light and dark appearances receive equal care and follow the system preference. Semantic states must remain distinguishable without color alone.

## Foundation implementation

The initial Qt Quick interface uses the platform color palette and Cosmic-inspired neutral surfaces. Filesystem enumeration lives in a separate read-only C++ model. Navigation and presentation remain in QML. No browser engine or mandatory shared UI framework is used.

The approved navigation, view modes, previews, glass treatments, and dual-pane mode define the product direction; they are not all implemented in this foundation phase.

## Semantic icons

Icon rules are data-driven. Resolve a user override first, then a special filesystem location, exact filename, recognized folder name, file extension, MIME type, and finally the system icon theme. Recognized folder names and exact filenames receive distinct icons; extensions map common file families to distinct icons. Special locations such as the home folder, root, removable volumes, and trash receive dedicated icons. Folder artwork uses original SVGs with multicolored semantic variants. Cache resolved icons by rule and filesystem identity, and generate thumbnails only when requested. Render symlink and filesystem status as overlays with shapes or symbols as well as color.

This specifies the icon system; the full icon collection and resolver are outside the foundation phase.
