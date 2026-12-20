<img width="3099" height="1833" alt="image" src="https://github.com/user-attachments/assets/e76989c5-a761-48ea-a35e-f28ff79acb82" />

# Viewpoints

**Fast interactive linked scatter plots for exploring large multivariate datasets.**

Viewpoints is a tool for visual exploration of high-dimensional data. It displays multiple scatter plots in a configurable grid, with **linked brushing** — selecting points in one plot instantly highlights the same data rows across all other plots. This makes it easy to discover correlations, clusters, and outliers across many variables simultaneously.

Originally developed by Creon Levit and Paul Gazis at NASA, Viewpoints has been modernized with a contemporary graphics and UI stack while preserving the interactive exploration workflow of the original.

## Download (macOS, Apple Silicon)

**[Download Viewpoints.dmg](https://github.com/MrCreonLevit/vp/releases/latest/download/Viewpoints.dmg)** — standalone macOS app for Apple Silicon (M1/M2/M3/M4). No dependencies required. *(For Intel Macs or other platforms, see [Building from source](#building-from-source) below.)*

1. Download and open `Viewpoints.dmg`
2. Drag `vp.app` to Applications
3. The DMG is **ad-hoc signed, not notarized**, so macOS Gatekeeper will block it until you remove the quarantine flag (or [build from source](#building-from-source) instead):
   ```bash
   xattr -cr /Applications/vp.app
   ```
4. Double-click `vp.app` to launch

To load data: drag a CSV, TSV, or Parquet file onto the app, use **File → Open**, or run it from the terminal:
```bash
/Applications/vp.app/Contents/MacOS/vp data/nuclides/nuclides-with-pictures.parquet
```

## Features

### Data Visualization
- **Multi-plot grid** — configurable NxM grid of scatter plots, each showing a different pair (or more) of variables; **draggable dividers** between plots to resize rows and columns independently
- **Linked brushing** — select points in any plot, see them highlighted in all plots. Updates dynamically.
- **7 different brushes** — each with independent color, opacity, symbol, and size; "All" button to apply changes to every brush at once
- **10 procedural point symbols** — circle, square, diamond, triangles, cross, plus, star, ring, outlines (SDF-based, crisp at any zoom)
- **Additive blending** — dense regions glow brighter, revealing structure in overplotted data
- **9 selectable colormaps** — Viridis, Plasma, Inferno, Turbo, Hot, Cool, Grayscale, Blue-Red (viewport-aware density recomputation on zoom/pan). Color based on density or any variable.
- **Marginal histograms** — staircase outlines along each axis, adjustable number of bins, per-plot toggle
- **Grid lines** at nice values with aligned tick labels. Perplot toggle.
- **Hover datapoint details** — hover over a point to see all variable values in a popup (toggle with **T** key or global checkbox; on by default)
- **Selection rectangle** with real-time coordinate and percentage display
- **Status bar** — persistent display of dataset info and selection count with percentage
- **Automatic point sizing and opacity** — default point size and opacity scale with dataset size and zoom level

### Data Handling
- **ASCII/CSV/TSV** file loading with progress bar
- **Apache Parquet** file loading via Arrow C++ (optional dependency)
- **Command-line loading** — `vp -i data.csv` or `vp data.parquet`. `-n N` caps rows (default 20 million; `-n 0` is unlimited)
- **Categorical/string columns** — columns containing non-numeric strings are automatically detected and encoded as integers (alphabetically sorted). Category names appear in axis tick labels, selection coordinates, and hover details. Saved files restore the original strings.
- **Row index column** — a synthetic "Index" column (0, 1, 2, ...) is appended on load, useful for single-column datasets or as a time proxy
- **Constant-column removal** — columns with a single value are automatically dropped on load
- **Save All / Save Selected** — export data or just brushed points as Parquet or CSV
- **10 normalization modes** — Min-Max, +only, Max |val|, Trim percentile, 3 Sigma, Log10, Arctan, Rank, Gaussianize (per-plot, per-axis, smart defaults)
- **Large dataset subsampling** — datasets over 4M points are automatically subsampled per plot for GPU memory management. File load also caps rows (20M default) and columns (4096). Embedded per-point PNGs are decoded on hover, not copied into RAM at load.
- **FAST** can render and re-render millions of points in all plots simultaneously at interactive speeds on a Mac with Apple Silicon. 

### Interaction
- **Trackpad Scroll** (two-finger) or shift-drag to pan
- **Trackpad pinch** or scroll wheel to zoom, centered on pinch point
- **Drag** to select points with a rectangle
- **Cmd+drag** to extend selection (add to existing)
- **Option+drag** to translate/move the selection rectangle
- **Axis linking** — link a variable so panning/zooming propagates to all plots sharing it; **Opt+scroll** to independently scale axes
- **Double-click** any plot to quickly select a brush from a colored popup menu
- **Click axis labels** to change the variable via a popup menu
- **Defer Redraws** toggle for smooth interaction with very large datasets
- **Randomize Axes** button per plot
- **Kill Selected** — permanently remove selected points from dataset
- **3D rotation** — optional Z-axis with screen-space rotation sliders for both Y and X axes, spin/rock animation for each, and per-axis reset buttons; rotations always follow screen axes regardless of prior rotations (accumulated rotation matrix)
- **Arrow-key selection stepping** — step through individual points with arrow keys
- Keyboard shortcuts: **C** clear selection, **I** invert selection, **D** toggle deselected points, **K** kill selected, **T** toggle hover details, **R** reset active view, **Shift+R** reset all views, **Cmd+S** save all, **Cmd+Shift+S** save selected, **Q** quit

### Control Panel
- **Grid-based plot selector** matching the plot layout, controls affect one plot
- **Per-plot controls** — axis selectors, normalization, link, point size, opacity, histogram bins, show/hide unselected, grid lines, histograms, 3D rotation
- **All plots tab** controls affect all plots
- **Per-brush controls** — color picker with alpha (double-click), symbol selector, size offset, opacity offset; right-click to reset. "All" to control all brushes.
- **Color map controls** — density-based or variable-based colormaps with plot background brightness adjustment
- **Scrollable panels** for small windows

### Performance
- **GPU selection buffer** — selection state stored in a WebGPU storage buffer; the shader handles coloring via uniform lookup, eliminating CPU-side vertex buffer rebuilds on selection changes (~8x less CPU→GPU bandwidth)
- **GPU-accelerated rendering** — instanced quad rendering with SDF fragment shaders
- **Multiple render pipelines** — additive blending, alpha-blended overlays, histogram/grid/selection overlays

## Technology

| Component | Technology |
|-----------|-----------|
| Language | C++20 + Objective-C++ (macOS dependant code only, isolated in one file) |
| GUI Framework | wxWidgets 3.3 |
| GPU Rendering | WebGPU via wgpu-native (Metal backend on macOS) |
| Data Files | CSV/TSV/ASCII + Apache Parquet (optional, via Arrow C++) |
| Build System | CMake |
| Platforms | macOS (Linux/Windows possible with platform surface code) |

## Building from source

### Prerequisites (macOS)

Required:
```bash
brew install wxwidgets wgpu-native cmake
```

Optional (for Parquet file support):
```bash
brew install apache-arrow
```

### Build

```bash
git clone https://github.com/MrCreonLevit/vp.git
cd vp
make
```

CMake will report whether Parquet support is enabled:
```
-- Parquet support: enabled
```

### Run

```bash
# Default (loads data/sampledata.txt)
./build/vp.app/Contents/MacOS/vp

# With a data file (CSV, TSV, or Parquet)
./build/vp.app/Contents/MacOS/vp data/nuclides/nuclides-with-pictures.parquet
./build/vp.app/Contents/MacOS/vp -i data/sampledata.txt

# Or launch as a macOS app
open build/vp.app
```

## Project Structure

```
vp/
├── CMakeLists.txt          Build configuration
├── README.md               This file
├── LICENSE                  MIT License
├── src/                    Modern source code
│   ├── main.cpp            Application entry point
│   ├── ViewpointsApp.*     wxApp subclass with command-line parsing
│   ├── MainFrame.*         Main window, grid layout, linked brushing
│   ├── WebGPUCanvas.*      GPU-rendered scatter plot canvas
│   ├── WebGPUContext.*     Shared WebGPU device/pipeline/shader resources
│   ├── ControlPanel.*      Tabbed control panel UI
│   ├── DataManager.*       File loading (CSV + Parquet) and data storage
│   ├── Normalize.*         11 normalization/transform modes
│   ├── ColorMap.*           9 density-based colormaps
│   ├── Brush.h             Brush color definitions
│   ├── VerticalLabel.h     Rotated Y-axis label widget
│   └── Info.plist.in       macOS app bundle metadata
├── shaders/                WGSL shader reference
├── data/                   Sample data files
│   ├── sampledata.txt      Inline skating EMG (29,900 rows)
│   ├── sampledata1000.txt  Smaller sample
│   └── nuclides/           IAEA nuclear properties (3,386 nuclides, 17 variables)
└── legacy/                 Original C++98/FLTK source (reference)
```

## History

Viewpoints was originally written in C++98 with FLTK and OpenGL (2005–2015) for interactive exploration of NASA datasets. This modern rewrite (2025–2026) replaces the entire rendering and UI stack while preserving the core linked-brushing workflow.

## Authors

- **Creon Levit** — original author and modernization
- **Paul Gazis** — original co-author
- Modernization assisted by Claude (Anthropic)

## License

MIT License. See [LICENSE](LICENSE) for details.
