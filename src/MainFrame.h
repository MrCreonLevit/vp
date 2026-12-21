// Viewpoints (MIT License) - See LICENSE file
#pragma once

#include <wx/wx.h>
#include <wx/timer.h>
#include "DataManager.h"
#include "WebGPUContext.h"
#include "Normalize.h"
#include "Brush.h"
#include "ColorMap.h"
#include "VerticalLabel.h"
#include "ChatPanel.h"
#include <vector>
#include <array>
#include <unordered_map>
#include <thread>
#include <mutex>
#include <atomic>

class WebGPUCanvas;
class ControlPanel;
class PointTooltip;
struct BrushColor;

struct PlotConfig {
    size_t xCol = 0;
    size_t yCol = 1;
    int zCol = -1;  // -1 = "None" (2D mode), 0+ = column index
    bool xLocked = false;
    bool yLocked = false;
    NormMode xNorm = NormMode::MinMax;
    NormMode yNorm = NormMode::MinMax;
    NormMode zNorm = NormMode::MinMax;
    float rotationY = 0.0f;  // slider value (degrees, 0-360)
    float rotationX = 0.0f;  // slider value (degrees, 0-360)
    float rotationZ = 0.0f;  // slider value (degrees, 0-360)
    float rotMatrix[9] = {1,0,0, 0,1,0, 0,0,1};  // accumulated rotation (row-major 3x3)
    bool showUnselected = true;
    bool showGridLines = false;
    bool showHistograms = true;
    float pointSize = 6.0f;
    float opacity = 0.05f;
    int histBins = 64;
};

class MainFrame : public wxFrame {
public:
    MainFrame();
    ~MainFrame();
    void LoadFileFromPath(const std::string& path);
    void SetMaxRows(size_t maxRows) { m_maxRows = maxRows; }
    void StartStdinReader(const std::string& header);

private:
    void CreateMenuBar();
    void CreateLayout();
    void RebuildGrid();
    void LoadFile(const std::string& path);
    void UpdatePlot(int plotIndex);
    void UpdateAllPlots();
    void SetActivePlot(int plotIndex);
    void HighlightAllPlots();
    void PropagateSelection(const std::vector<int>& selection);
    void HandleBrushRect(int plotIndex, float x0, float y0, float x1, float y1, int brushMode);
    void ClearAllSelections();
    void KillSelectedPoints();
    void InvertAllSelections();
    NormMode DefaultNormForColumn(size_t col) const;

      // Logging helpers. ExecuteCommand runs a parsed action-log sentence.
    void ExecuteCommand(const wxString& line);
    bool RunCommandFile(const std::string& path);
    static constexpr int kMaxMacroDepth = 8;
    static constexpr int kMaxMacroLines = 10000;
    int m_macroDepth = 0;
    bool m_commandFailed = false;
    void LogAction(const wxString& line);              // discrete actions (immediate)
    void LogActionThrottled(const wxString& key, const wxString& text);   // continuous
    wxString ColName(size_t col) const;                 // dataset column name or "(col N)"
    wxString PlotLoc(int plotIndex) const;              // "plot(r,c)" from plotIndex
    wxString LogAxisRange(float lo, float hi, size_t col) const;  // "lo, hi" with categories
    void LogViewChange(int plotIndex, const char* op, bool throttled);
    bool LogIsVisible() const;
    void LogPlotSashIfVisible();
    void SetupLogThrottle();

    void OnOpen(wxCommandEvent& event);
    void OnSave(bool selectedOnly);
    void OnQuit(wxCommandEvent& event);
    void OnAbout(wxCommandEvent& event);
    void OnAddRow(wxCommandEvent& event);
    void OnAddCol(wxCommandEvent& event);
    void OnRemoveRow(wxCommandEvent& event);
    void OnRemoveCol(wxCommandEvent& event);
    void OnToggleLog(wxCommandEvent& event);

    WebGPUContext m_gpuContext;

    static constexpr int NUM_TICKS = 5;

    static constexpr int MAX_NICE_TICKS = 10;

    struct PlotWidgets {
        wxPanel* cellPanel = nullptr;
        wxStaticText* xLabel = nullptr;
        VerticalLabel* yLabel = nullptr;
        wxPanel* xTickPanel = nullptr;
        wxPanel* yTickPanel = nullptr;
        std::array<wxStaticText*, MAX_NICE_TICKS> xTicks = {};
        std::array<wxStaticText*, MAX_NICE_TICKS> yTicks = {};
        // Canvas margin panels (for overflow arrows)
        wxPanel* topMargin = nullptr;
        wxPanel* rightMargin = nullptr;
        // Overflow arrow indicators (positioned outside canvas edges)
        wxStaticText* arrowLeft = nullptr;
        wxStaticText* arrowRight = nullptr;
        wxStaticText* arrowTop = nullptr;
        wxStaticText* arrowBottom = nullptr;
    };

    std::vector<WebGPUCanvas*> m_canvases;
    std::vector<PlotWidgets> m_plotWidgets;
    std::vector<PlotConfig> m_plotConfigs;
    int m_gridRows = 2;
    int m_gridCols = 2;
    int m_activePlot = 0;
    wxPanel* m_gridPanel = nullptr;

    // Grid proportions (fractions summing to 1.0)
    std::vector<double> m_colWidths;
    std::vector<double> m_rowHeights;

    // Divider drag state
    static constexpr int GRID_GAP = 4;
    static constexpr int CORNER_GRAB = 14;    // larger hit radius for intersection grabs
    static constexpr int MIN_CELL_W = 80;
    static constexpr int MIN_CELL_H = 60;

    enum class DividerHit { None, Vertical, Horizontal, Intersection };
    DividerHit m_dividerHit = DividerHit::None;
    int m_dragCol = -1;
    int m_dragRow = -1;
    bool m_draggingDivider = false;
    wxPoint m_dragStart;
    double m_dragStartColWidth0 = 0, m_dragStartColWidth1 = 0;
    double m_dragStartRowHeight0 = 0, m_dragStartRowHeight1 = 0;

    void LayoutGrid();
    void PositionOverflowArrows(int plotIndex);
    void OnGridSize(wxSizeEvent& event);
    void OnGridMouse(wxMouseEvent& event);
    DividerHit HitTestDivider(int x, int y, int& col, int& row);

    void ApplyLogWidth(int width);
    void OnLogSashMouse(wxMouseEvent& event);
    void OnLogSashCaptureLost(wxMouseCaptureLostEvent& event);
    void EndLogSashDrag();

    ControlPanel* m_controlPanel = nullptr;
    ChatPanel* m_logPanel = nullptr;
    wxPanel* m_logSash = nullptr;
    wxSizer* m_logSizer = nullptr;
    int m_logWidth = 360;
    bool m_draggingLogSash = false;
    int m_logSashDragStartScreenX = 0;
    int m_logWidthStart = 0;
    static constexpr int MIN_LOG_W = 160;
    LogThrottle* m_logThrottle = nullptr;
    wxTimer m_logTimer;
    static constexpr int LOG_FLUSH_MS = 150;
    void OnLogTick(wxTimerEvent& event);
    DataManager m_dataManager;
    std::vector<int> m_selection;
    int m_activeBrush = 1;
    std::vector<BrushColor> m_brushColors;
    size_t m_maxRows = kDefaultMaxRows;  // 0 = unlimited
    wxString m_dataStatusText;  // persistent "N rows x M columns" for status bar
    ColorMapType m_colorMap = ColorMapType::Default;
    int m_colorVariable = 0;  // 0 = position, 1+ = column index
    bool m_colorMapReversed = false;
    float m_bgBrightness = 0.0f;
    bool m_additiveSelected = false;

    // Tooltip state
    std::vector<PointTooltip*> m_tooltips;
    bool m_globalTooltip = true;
    int m_hoveredDataRow = -1;
    wxString BuildTooltipText(int dataRow);
    void HideAllTooltips();

    // Normalized column cache: avoids recomputing on every brush drag
    struct NormCacheKey {
        size_t col;
        NormMode mode;
        bool operator==(const NormCacheKey& o) const { return col == o.col && mode == o.mode; }
    };
    struct NormCacheHash {
        size_t operator()(const NormCacheKey& k) const {
            return std::hash<size_t>()(k.col) ^ (std::hash<int>()(static_cast<int>(k.mode)) << 16);
        }
    };
    std::unordered_map<NormCacheKey, std::vector<float>, NormCacheHash> m_normCache;
    const std::vector<float>& GetNormalized(size_t col, NormMode mode);
    void InvalidateNormCache();

    // Stdin streaming mode
    std::thread m_stdinThread;
    std::mutex m_stdinMutex;
    std::atomic<bool> m_stdinRunning{false};
    std::vector<std::string> m_stdinSnapshot;  // guarded by m_stdinMutex
    std::string m_stdinHeader;
    bool m_stdinFirstSnapshot = true;
    std::vector<int> m_stdinPrevPIDs;  // PIDs from previous snapshot for selection tracking
    void OnStdinSnapshot(wxCommandEvent& event);

    enum {
        ID_AddRow = wxID_HIGHEST + 1,
        ID_AddCol,
        ID_RemoveRow,
        ID_RemoveCol,
        ID_ResetViews,
        ID_SaveAll,
        ID_SaveSelected,
        ID_Shortcuts,
        ID_StdinSnapshot,
        ID_ToggleLog,
     };
 };
