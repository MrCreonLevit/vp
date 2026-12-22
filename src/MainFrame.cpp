// Viewpoints (MIT License) - See LICENSE file
#include "MainFrame.h"
#include "WebGPUCanvas.h"
#include "ControlPanel.h"
#include "CommandParser.h"
#include <wx/popupwin.h>
#include <wx/progdlg.h>
#include <wx/mstream.h>
#include <wx/display.h>
#include <algorithm>
#include <cmath>
#include <random>
#include <queue>
#include <unordered_set>
#include <cctype>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <iostream>

// Pre-multiply a row-major 3x3 rotation matrix by Ry(deg) or Rx(deg).
// R_new = R_delta * R_old — rotates around screen axis.
static void mat3PreRotateY(float* m, float deg) {
    float rad = deg * 3.14159265f / 180.0f;
    float c = std::cos(rad), s = std::sin(rad);
    // Ry = [ c 0 s; 0 1 0; -s 0 c ]  (row-major)
    // new_row0 = c*row0 + s*row2, new_row2 = -s*row0 + c*row2
    float r0[3] = {m[0], m[1], m[2]};
    float r2[3] = {m[6], m[7], m[8]};
    m[0] =  c*r0[0] + s*r2[0]; m[1] =  c*r0[1] + s*r2[1]; m[2] =  c*r0[2] + s*r2[2];
    m[6] = -s*r0[0] + c*r2[0]; m[7] = -s*r0[1] + c*r2[1]; m[8] = -s*r0[2] + c*r2[2];
}

static void mat3PreRotateX(float* m, float deg) {
    float rad = deg * 3.14159265f / 180.0f;
    float c = std::cos(rad), s = std::sin(rad);
    // Rx = [ 1 0 0; 0 c -s; 0 s c ]  (row-major)
    // new_row1 = c*row1 - s*row2, new_row2 = s*row1 + c*row2
    float r1[3] = {m[3], m[4], m[5]};
    float r2[3] = {m[6], m[7], m[8]};
    m[3] = c*r1[0] - s*r2[0]; m[4] = c*r1[1] - s*r2[1]; m[5] = c*r1[2] - s*r2[2];
    m[6] = s*r1[0] + c*r2[0]; m[7] = s*r1[1] + c*r2[1]; m[8] = s*r1[2] + c*r2[2];
}

static void mat3PreRotateZ(float* m, float deg) {
    float rad = deg * 3.14159265f / 180.0f;
    float c = std::cos(rad), s = std::sin(rad);
    // Rz = [ c -s 0; s c 0; 0 0 1 ]  (row-major)
    // new_row0 = c*row0 - s*row1, new_row1 = s*row0 + c*row1
    float r0[3] = {m[0], m[1], m[2]};
    float r1[3] = {m[3], m[4], m[5]};
    m[0] = c*r0[0] - s*r1[0]; m[1] = c*r0[1] - s*r1[1]; m[2] = c*r0[2] - s*r1[2];
    m[3] = s*r0[0] + c*r1[0]; m[4] = s*r0[1] + c*r1[1]; m[5] = s*r0[2] + c*r1[2];
}

static float angleDelta(float newAngle, float oldAngle) {
    float d = newAngle - oldAngle;
    while (d > 180.0f) d -= 360.0f;
    while (d < -180.0f) d += 360.0f;
    return d;
}

static void mat3Identity(float* m) {
    const float id[9] = {1,0,0, 0,1,0, 0,0,1};
    std::memcpy(m, id, sizeof(id));
}

// Lightweight tooltip popup for displaying point values and up to kMaxPointImageCols images
class PointTooltip : public wxPopupWindow {
public:
    PointTooltip(wxWindow* parent) : wxPopupWindow(parent, wxBORDER_SIMPLE) {
        SetBackgroundColour(wxColour(25, 25, 38));
        m_sizer = new wxBoxSizer(wxHORIZONTAL);

        m_text = new wxStaticText(this, wxID_ANY, "");
        m_text->SetForegroundColour(wxColour(200, 210, 230));
        m_text->SetBackgroundColour(wxColour(25, 25, 38));
        auto font = m_text->GetFont();
        font.SetPointSize(font.GetPointSize() - 1);
        font.SetFamily(wxFONTFAMILY_TELETYPE);
        m_text->SetFont(font);
        m_sizer->Add(m_text, 0, wxALL | wxALIGN_TOP, 6);

        m_imageRow = new wxBoxSizer(wxVERTICAL);
        for (size_t i = 0; i < kMaxPointImageCols; ++i) {
            auto* slot = new wxPanel(this);
            slot->SetBackgroundColour(wxColour(25, 25, 38));
            auto* vs = new wxBoxSizer(wxVERTICAL);

            auto* bmp = new wxStaticBitmap(slot, wxID_ANY, wxNullBitmap);
            vs->Add(bmp, 0, wxALIGN_CENTER_HORIZONTAL);

            auto* lbl = new wxStaticText(slot, wxID_ANY, "");
            lbl->SetForegroundColour(wxColour(150, 160, 185));
            lbl->SetBackgroundColour(wxColour(25, 25, 38));
            auto lfont = lbl->GetFont();
            lfont.SetPointSize(std::max(8, lfont.GetPointSize() - 2));
            lbl->SetFont(lfont);
            lbl->Hide();
            vs->Add(lbl, 0, wxALIGN_CENTER_HORIZONTAL | wxTOP, 2);

            slot->SetSizer(vs);
            slot->Hide();
            int flags = wxALIGN_CENTER_HORIZONTAL | (i > 0 ? wxTOP : 0);
            m_imageRow->Add(slot, 0, flags, i > 0 ? 8 : 0);
            m_slots[i] = {slot, bmp, lbl};
        }
        m_sizer->Add(m_imageRow, 0, wxTOP | wxBOTTOM | wxRIGHT | wxLEFT | wxALIGN_TOP, 8);

        SetSizer(m_sizer);
    }

    void ShowAt(const wxString& content, const wxPoint& cursorScreenPos,
                const std::vector<PointImage>& images) {
        m_text->SetLabel(content);

        const int maxH = 200;
        const int maxW = 340;
        size_t shown = 0;
        std::vector<std::pair<wxBitmap, wxString>> decoded;
        decoded.reserve(std::min(images.size(), kMaxPointImageCols));

        for (size_t i = 0; i < images.size() && decoded.size() < kMaxPointImageCols; ++i) {
            const auto& bytes = images[i].bytes;
            if (bytes.empty() || !imageBlobWithinLimits(bytes.data(), bytes.size()))
                continue;
            wxMemoryInputStream stream(bytes.data(), bytes.size());
            wxBitmapType imgType = isJpegBlob(bytes.data(), bytes.size())
                ? wxBITMAP_TYPE_JPEG : wxBITMAP_TYPE_PNG;
            wxImage img(stream, imgType);
            if (!img.IsOk())
                continue;
            int w = img.GetWidth(), h = img.GetHeight();
            if (w > maxW || h > maxH) {
                double scale = std::min((double)maxW / w, (double)maxH / h);
                img.Rescale(std::max(1, (int)std::round(w * scale)),
                            std::max(1, (int)std::round(h * scale)),
                            wxIMAGE_QUALITY_BICUBIC);
            }
            decoded.emplace_back(wxBitmap(img), wxString::FromUTF8(images[i].label));
        }

        bool showLabels = decoded.size() > 1;
        for (size_t i = 0; i < kMaxPointImageCols; ++i) {
            if (i < decoded.size()) {
                m_slots[i].bitmap->SetBitmap(decoded[i].first);
                if (showLabels && !decoded[i].second.empty()) {
                    m_slots[i].label->SetLabel(decoded[i].second);
                    m_slots[i].label->Show();
                } else {
                    m_slots[i].label->Hide();
                }
                m_slots[i].panel->Layout();
                m_slots[i].panel->Fit();
                m_slots[i].panel->Show();
                shown++;
            } else {
                m_slots[i].panel->Hide();
            }
        }
        m_sizer->Show(m_imageRow, shown > 0);

        Layout();
        Fit();

        // Keep tooltip inside the current display's work area
        wxSize sz = GetSize();
        wxPoint pos(cursorScreenPos.x + 12, cursorScreenPos.y + 12);
        int dispIdx = wxDisplay::GetFromPoint(cursorScreenPos);
        if (dispIdx == wxNOT_FOUND) dispIdx = 0;
        if (dispIdx >= 0 && dispIdx < (int)wxDisplay::GetCount()) {
            wxRect area = wxDisplay(dispIdx).GetClientArea();
            if (pos.x + sz.GetWidth() > area.GetRight())
                pos.x = cursorScreenPos.x - sz.GetWidth() - 12;
            if (pos.y + sz.GetHeight() > area.GetBottom())
                pos.y = cursorScreenPos.y - sz.GetHeight() - 12;
            pos.x = std::max(area.GetLeft(), std::min(pos.x, area.GetRight() - sz.GetWidth()));
            pos.y = std::max(area.GetTop(), std::min(pos.y, area.GetBottom() - sz.GetHeight()));
        }

        SetPosition(pos);
        if (!IsShown()) Show();
    }

private:
    struct ImageSlot {
        wxPanel* panel = nullptr;
        wxStaticBitmap* bitmap = nullptr;
        wxStaticText* label = nullptr;
    };
    wxBoxSizer* m_sizer;
    wxBoxSizer* m_imageRow;
    ImageSlot m_slots[kMaxPointImageCols];
    wxStaticText* m_text;
};

// Compute "nice" tick values (1, 2, 5 × 10^n series)
static std::vector<float> computeNiceTicks(float rangeMin, float rangeMax, int approxCount) {
    float range = rangeMax - rangeMin;
    if (range <= 0.0f) return {};
    float roughStep = range / approxCount;
    float mag = std::pow(10.0f, std::floor(std::log10(roughStep)));
    float residual = roughStep / mag;
    float niceStep;
    if (residual <= 1.5f) niceStep = mag;
    else if (residual <= 3.5f) niceStep = 2.0f * mag;
    else if (residual <= 7.5f) niceStep = 5.0f * mag;
    else niceStep = 10.0f * mag;

    float start = std::ceil(rangeMin / niceStep) * niceStep;
    std::vector<float> ticks;
    for (float v = start; v <= rangeMax + niceStep * 0.001f; v += niceStep)
        ticks.push_back(v);
    return ticks;
}

// Format a number compactly using SI suffixes for large values
static wxString formatCompact(float val) {
    if (val == 0.0f) return "0";
    float absVal = std::abs(val);
    const char* sign = val < 0 ? "-" : "";
    if (absVal >= 1e9f)
        return wxString::Format("%s%.3gB", sign, absVal / 1e9f);
    if (absVal >= 1e6f)
        return wxString::Format("%s%.3gM", sign, absVal / 1e6f);
    if (absVal >= 1e4f)
        return wxString::Format("%s%.3gk", sign, absVal / 1e3f);
    if (absVal >= 1.0f)
        return wxString::Format("%s%.4g", sign, absVal);
    if (absVal >= 0.001f)
        return wxString::Format("%s%.4g", sign, absVal);
    return wxString::Format("%s%.2g", sign, absVal);
}

MainFrame::MainFrame()
    : wxFrame(nullptr, wxID_ANY, "Viewpoints")
{
    // Size window to 95% of usable screen area
    wxRect clientArea = wxGetClientDisplayRect();  // excludes dock/menubar
    int w = static_cast<int>(clientArea.width * 0.95);
    int h = static_cast<int>(clientArea.height * 0.95);
    SetSize(w, h);
    Centre();

    // Initialize default brush colors
    // Brush 0 = unselected points (uses vertex/colormap color by default)
    m_brushColors.push_back({0.15f, 0.4f, 1.0f, 1.0f, SYMBOL_CIRCLE, 0.0f, 0.0f, true});
    // Brushes 1-7 = selection brushes
    for (int i = 0; i < NUM_BRUSHES; i++)
        m_brushColors.push_back({kDefaultBrushes[i].r, kDefaultBrushes[i].g, kDefaultBrushes[i].b, 1.0f, SYMBOL_CIRCLE});

    // Initialize shared GPU context before creating any canvases
    if (!m_gpuContext.Initialize()) {
        wxMessageBox("Failed to initialize WebGPU", "Fatal Error", wxOK | wxICON_ERROR);
    }

    CreateMenuBar();
    CreateLayout();
    CreateStatusBar();
    SetStatusText("Ready — use File > Open to load data");

    SetupLogThrottle();

    Bind(wxEVT_COMMAND_MENU_SELECTED, &MainFrame::OnStdinSnapshot, this, ID_StdinSnapshot);
    Bind(wxEVT_COMMAND_MENU_SELECTED, &MainFrame::OnToggleLog, this, ID_ToggleLog);
}

void MainFrame::CreateMenuBar() {
    auto* menuBar = new wxMenuBar();

    auto* fileMenu = new wxMenu();
    fileMenu->Append(wxID_OPEN, "&Open...\tCtrl+O", "Open a data file");
    fileMenu->AppendSeparator();
    fileMenu->Append(ID_SaveAll, "Save &All...\tCtrl+S", "Save all data");
    fileMenu->Append(ID_SaveSelected, "Save &Selected...\tCtrl+Shift+S", "Save selected points");
    fileMenu->AppendSeparator();
    fileMenu->Append(wxID_EXIT, "&Quit\tCtrl+Q", "Quit Viewpoints");
    menuBar->Append(fileMenu, "&File");

    auto* viewMenu = new wxMenu();
    viewMenu->Append(ID_AddRow, "Add Row\tCtrl+Shift+R", "Add a row of plots");
    viewMenu->Append(ID_AddCol, "Add Column\tCtrl+Shift+D", "Add a column of plots");
    viewMenu->AppendSeparator();
    viewMenu->Append(ID_RemoveRow, "Remove Row", "Remove bottom row");
    viewMenu->Append(ID_RemoveCol, "Remove Column", "Remove right column");
    viewMenu->AppendSeparator();
    viewMenu->Append(ID_ResetViews, "Reset View\tR", "Reset pan and zoom on active plot");
    viewMenu->AppendSeparator();
    viewMenu->Append(ID_ToggleLog, "Show/Hide Actions Log\tCtrl+L",
                            "Toggle the output-only action log panel");
    menuBar->Append(viewMenu, "&View");

    auto* helpMenu = new wxMenu();
    helpMenu->Append(ID_Shortcuts, "&Shortcuts", "Show keyboard and mouse shortcuts");
    helpMenu->AppendSeparator();
    helpMenu->Append(wxID_ABOUT, "&About...", "About Viewpoints");
    menuBar->Append(helpMenu, "&Help");

    SetMenuBar(menuBar);

    Bind(wxEVT_MENU, &MainFrame::OnOpen, this, wxID_OPEN);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { OnSave(false); }, ID_SaveAll);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { OnSave(true); }, ID_SaveSelected);
    Bind(wxEVT_MENU, &MainFrame::OnQuit, this, wxID_EXIT);
    Bind(wxEVT_MENU, &MainFrame::OnAbout, this, wxID_ABOUT);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        wxMessageBox(
            "Mouse\n"
            "  Click plot: activate\n"
            "  Drag: select (brush) points\n"
            "  Double-click: choose brush\n"
            "  Opt+drag: move selection\n"
            "  Cmd+drag: add to selection\n"
            "  Cmd+drag inside selection: extend selection by painting\n"
            "  Cmd+Opt+drag inside selection: remove from selection by painting\n"
            "  Shift+drag: pan\n"
            "  Scroll: pan\n"
            "  Pinch: zoom\n"
            "  Opt+scroll: independently scale axes\n"
            "\n"
            "Keyboard\n"
            "  C: clear selection\n"
            "  D: toggle deselected points\n"
            "  I: invert selection\n"
            "  K: kill selected points\n"
            "  T: toggle hover details\n"
            "  R: reset active view\n"
            "  Shift+R: reset all views\n"
            "  Arrow keys: step selection\n"
            "  Cmd+S: save all data\n"
            "  Cmd+Shift+S: save selected\n"
            "  Q: quit",
            "Shortcuts", wxOK | wxICON_INFORMATION, this);
    }, ID_Shortcuts);
    Bind(wxEVT_MENU, &MainFrame::OnAddRow, this, ID_AddRow);
    Bind(wxEVT_MENU, &MainFrame::OnAddCol, this, ID_AddCol);
    Bind(wxEVT_MENU, &MainFrame::OnRemoveRow, this, ID_RemoveRow);
    Bind(wxEVT_MENU, &MainFrame::OnRemoveCol, this, ID_RemoveCol);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        if (m_activePlot >= 0 && m_activePlot < (int)m_canvases.size()) {
            m_canvases[m_activePlot]->ResetView();
            m_plotConfigs[m_activePlot].rotationY = 0.0f;
            m_plotConfigs[m_activePlot].rotationX = 0.0f;
            m_plotConfigs[m_activePlot].rotationZ = 0.0f;
            mat3Identity(m_plotConfigs[m_activePlot].rotMatrix);
            m_controlPanel->StopSpinRock(m_activePlot);
            m_controlPanel->SetPlotConfig(m_activePlot, m_plotConfigs[m_activePlot]);
            LogViewChange(m_activePlot, "Reset view", false);
        }
    }, ID_ResetViews);
}

void MainFrame::CreateLayout() {
    auto* mainSizer = new wxBoxSizer(wxHORIZONTAL);

    m_controlPanel = new ControlPanel(this);
    mainSizer->Add(m_controlPanel, 0, wxEXPAND);

    m_gridPanel = new wxPanel(this);
    m_gridPanel->SetBackgroundColour(wxColour(120, 120, 130));
    m_gridPanel->Bind(wxEVT_SIZE, &MainFrame::OnGridSize, this);
    m_gridPanel->Bind(wxEVT_LEFT_DOWN, &MainFrame::OnGridMouse, this);
    m_gridPanel->Bind(wxEVT_LEFT_UP, &MainFrame::OnGridMouse, this);
    m_gridPanel->Bind(wxEVT_MOTION, &MainFrame::OnGridMouse, this);
    mainSizer->Add(m_gridPanel, 1, wxEXPAND);

    // Sash between plot grid and log — same 4px grey gap as plot dividers.
    m_logSash = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxSize(GRID_GAP, -1));
    m_logSash->SetMinSize(wxSize(GRID_GAP, -1));
    m_logSash->SetMaxSize(wxSize(GRID_GAP, -1));
    m_logSash->SetBackgroundColour(wxColour(120, 120, 130));
    m_logSash->SetCursor(wxCursor(wxCURSOR_SIZEWE));
    m_logSash->Bind(wxEVT_LEFT_DOWN, &MainFrame::OnLogSashMouse, this);
    m_logSash->Bind(wxEVT_LEFT_UP, &MainFrame::OnLogSashMouse, this);
    m_logSash->Bind(wxEVT_MOTION, &MainFrame::OnLogSashMouse, this);
    m_logSash->Bind(wxEVT_MOUSE_CAPTURE_LOST, &MainFrame::OnLogSashCaptureLost, this);
    mainSizer->Add(m_logSash, 0, wxEXPAND);

    // Action log with a command line. Starts hidden; toggle via the View menu.
    // Hidden via sizer so the grid reclaims the width.
    m_logPanel = new ChatPanel(this, m_logWidth);
    m_logPanel->SetMinSize(wxSize(m_logWidth, 120));
    m_logPanel->onCommand = [this](const wxString& line) { ExecuteCommand(line); };
    mainSizer->Add(m_logPanel, 0, wxEXPAND);
    mainSizer->Show(m_logSash, false);
    mainSizer->Show(m_logPanel, false);
    m_logSizer = mainSizer;   // keep a handle to toggle the log element

    SetSizer(mainSizer);

    // Wire control panel callbacks — per-plot (carry plotIndex)
    m_controlPanel->onRandomizeAxes = [this](int plotIndex) {
        const auto& ds = m_dataManager.dataset();
        if (ds.numCols < 2) return;
        auto randomizeOne = [&](int i) {
            if (i < 0 || i >= (int)m_plotConfigs.size()) return;
            auto& cfg = m_plotConfigs[i];
            std::random_device rd;
            std::mt19937 rng(rd());
            std::uniform_int_distribution<size_t> dist(0, ds.numCols - 1);
            // Only randomize unlocked axes
            if (!cfg.xLocked) {
                cfg.xCol = dist(rng);
                cfg.xNorm = DefaultNormForColumn(cfg.xCol);
            }
            if (!cfg.yLocked) {
                cfg.yCol = dist(rng);
                while (cfg.yCol == cfg.xCol && ds.numCols > 1)
                    cfg.yCol = dist(rng);
                cfg.yNorm = DefaultNormForColumn(cfg.yCol);
            }
            m_controlPanel->SetPlotConfig(i, cfg);
            UpdatePlot(i);
        };
        if (plotIndex < 0) {
            for (int i = 0; i < (int)m_plotConfigs.size(); i++)
                randomizeOne(i);
            LogAction("Randomized axes on (all plots)");
            return;
        }
        randomizeOne(plotIndex);
        LogAction(wxString::Format("Randomized axes on %s", PlotLoc(plotIndex)));
     };

    m_controlPanel->onAxisChanged = [this](int plotIndex, int xCol, int yCol) {
        auto applyOne = [&](int i, int xc, int yc) {
            if (i < 0 || i >= (int)m_plotConfigs.size()) return;
            auto& cfg = m_plotConfigs[i];
            bool xChanged = xc >= 0 && cfg.xCol != static_cast<size_t>(xc);
            bool yChanged = yc >= 0 && cfg.yCol != static_cast<size_t>(yc);
            if (xc >= 0) cfg.xCol = static_cast<size_t>(xc);
            if (yc >= 0) cfg.yCol = static_cast<size_t>(yc);
            if (xChanged) cfg.xNorm = DefaultNormForColumn(cfg.xCol);
            if (yChanged) cfg.yNorm = DefaultNormForColumn(cfg.yCol);
            m_controlPanel->SetPlotConfig(i, cfg);
            UpdatePlot(i);
        };
        if (plotIndex < 0) {
            if (xCol < 0 && yCol < 0) return;
            for (int i = 0; i < (int)m_plotConfigs.size(); i++)
                applyOne(i, xCol, yCol);
            wxString msg = "Axis on (all plots):";
            if (xCol >= 0)
                msg += " x=" + ColName(static_cast<size_t>(xCol));
            if (yCol >= 0)
                msg += wxString(xCol >= 0 ? ", y=" : " y=") + ColName(static_cast<size_t>(yCol));
            LogAction(msg);
            return;
        }
        if (plotIndex >= (int)m_plotConfigs.size()) return;
        applyOne(plotIndex, xCol, yCol);
        LogAction(wxString::Format("Axis on %s: x=%s, y=%s",
            PlotLoc(plotIndex), ColName(static_cast<size_t>(xCol)),
            ColName(static_cast<size_t>(yCol))));
     };

    m_controlPanel->onAxisLockChanged = [this](int plotIndex, int xLock, int yLock) {
        auto applyOne = [&](int i) -> bool {
            if (i < 0 || i >= (int)m_plotConfigs.size()) return false;
            auto& cfg = m_plotConfigs[i];
            bool xChanged = xLock >= 0 && ((xLock != 0) != cfg.xLocked);
            bool yChanged = yLock >= 0 && ((yLock != 0) != cfg.yLocked);
            if (xLock >= 0) cfg.xLocked = xLock != 0;
            if (yLock >= 0) cfg.yLocked = yLock != 0;
            if (!xChanged && !yChanged) return false;

            // Propagate: link/unlink the same variable across all plots
            for (int j = 0; j < (int)m_plotConfigs.size(); j++) {
                if (j == i) continue;
                auto& other = m_plotConfigs[j];
                bool changed = false;
                if (xChanged) {
                    size_t col = cfg.xCol;
                    if (other.xCol == col) { other.xLocked = cfg.xLocked; changed = true; }
                    if (other.yCol == col) { other.yLocked = cfg.xLocked; changed = true; }
                }
                if (yChanged) {
                    size_t col = cfg.yCol;
                    if (other.xCol == col) { other.xLocked = cfg.yLocked; changed = true; }
                    if (other.yCol == col) { other.yLocked = cfg.yLocked; changed = true; }
                }
                if (changed)
                    m_controlPanel->SetPlotConfig(j, other);
            }
            m_controlPanel->SetPlotConfig(i, cfg);
            return true;
        };
        if (plotIndex < 0) {
            bool any = false;
            for (int i = 0; i < (int)m_plotConfigs.size(); i++)
                any = applyOne(i) || any;
            if (!any) return;
            wxString msg = "Axis lock on (all plots):";
            if (xLock >= 0)
                msg += wxString::Format(" x=%s", xLock ? "locked" : "unlocked");
            if (yLock >= 0)
                msg += wxString::Format(" y=%s", yLock ? "locked" : "unlocked");
            LogAction(msg);
            return;
        }
        if (!applyOne(plotIndex)) return;
        auto& cfg = m_plotConfigs[plotIndex];
        LogAction(wxString::Format("Axis lock on %s: x=%s y=%s",
            PlotLoc(plotIndex), cfg.xLocked ? "locked" : "unlocked",
            cfg.yLocked ? "locked" : "unlocked"));
      };

    // Axis lock callback is also wired per-canvas below in RebuildGrid

    m_controlPanel->onNormChanged = [this](int plotIndex, int xNorm, int yNorm) {
        auto applyOne = [&](int i) {
            if (i < 0 || i >= (int)m_plotConfigs.size()) return;
            if (xNorm >= 0)
                m_plotConfigs[i].xNorm = static_cast<NormMode>(xNorm);
            if (yNorm >= 0)
                m_plotConfigs[i].yNorm = static_cast<NormMode>(yNorm);
            m_controlPanel->SetPlotConfig(i, m_plotConfigs[i]);
            UpdatePlot(i);
        };
        if (plotIndex < 0) {
            if (xNorm < 0 && yNorm < 0) return;
            for (int i = 0; i < (int)m_plotConfigs.size(); i++)
                applyOne(i);
            wxString msg = "Normalization on (all plots):";
            if (xNorm >= 0)
                msg += wxString::Format(" x=%s", NormModeName(static_cast<NormMode>(xNorm)));
            if (yNorm >= 0)
                msg += wxString::Format("%s y=%s", xNorm >= 0 ? "," : "",
                    NormModeName(static_cast<NormMode>(yNorm)));
            LogAction(msg);
            return;
        }
        if (plotIndex >= (int)m_plotConfigs.size()) return;
        applyOne(plotIndex);
        LogAction(wxString::Format("Normalization on %s: x=%s, y=%s",
            PlotLoc(plotIndex), NormModeName(static_cast<NormMode>(xNorm)),
            NormModeName(static_cast<NormMode>(yNorm))));
      };

    m_controlPanel->onZAxisChanged = [this](int plotIndex, int zCol, int zNorm) {
        auto applyOne = [&](int i, int col, int norm) {
            if (i < 0 || i >= (int)m_plotConfigs.size()) return;
            auto& cfg = m_plotConfigs[i];
            bool newColumn = (col != cfg.zCol && col >= 0);
            cfg.zCol = col;
            if (newColumn)
                cfg.zNorm = DefaultNormForColumn(static_cast<size_t>(col));
            else if (norm >= 0)
                cfg.zNorm = static_cast<NormMode>(norm);
            UpdatePlot(i);
            m_controlPanel->SetPlotConfig(i, cfg);
        };
        if (plotIndex < 0) {
            bool setCol = zCol != kLeaveZ;
            bool setNorm = zNorm >= 0;
            if (!setCol && !setNorm) return;
            for (int i = 0; i < (int)m_plotConfigs.size(); i++) {
                auto& cfg = m_plotConfigs[i];
                int col = setCol ? zCol : cfg.zCol;
                bool newColumn = setCol && col >= 0 && col != cfg.zCol;
                cfg.zCol = col;
                // An explicit all-plots norm wins. A column-only change uses the
                // column's default norm when that plot's column actually changes.
                if (setNorm)
                    cfg.zNorm = static_cast<NormMode>(zNorm);
                else if (newColumn)
                    cfg.zNorm = DefaultNormForColumn(static_cast<size_t>(col));
                UpdatePlot(i);
                m_controlPanel->SetPlotConfig(i, cfg);
            }
            wxString msg = "Z-axis on (all plots):";
            if (setCol)
                msg += " " + (zCol < 0 ? wxString("none") : ColName(static_cast<size_t>(zCol)));
            if (setNorm) {
                msg += wxString::Format("%s norm=%s", setCol ? "," : "",
                    NormModeName(static_cast<NormMode>(zNorm)));
            } else if (setCol && zCol >= 0 && !m_plotConfigs.empty()) {
                bool same = true;
                NormMode n0 = m_plotConfigs[0].zNorm;
                for (int i = 1; i < (int)m_plotConfigs.size(); i++)
                    if (m_plotConfigs[i].zNorm != n0) { same = false; break; }
                if (same)
                    msg += ", norm=" + wxString(NormModeName(n0));
            }
            LogAction(msg);
            return;
        }
        if (plotIndex >= (int)m_plotConfigs.size()) return;
        applyOne(plotIndex, zCol, zNorm);
        wxString zAxis = zCol < 0 ? "none" : ColName(static_cast<size_t>(zCol));
        LogAction(wxString::Format("Z-axis on %s: %s, norm=%s",
            PlotLoc(plotIndex), zAxis,
            NormModeName(m_plotConfigs[plotIndex].zNorm)));
       };

    m_controlPanel->onRotationChanged = [this](int plotIndex, float angle, bool animated) {
        auto applyOne = [&](int i) {
            if (i < 0 || i >= (int)m_plotConfigs.size() || i >= (int)m_canvases.size()) return;
            auto& cfg = m_plotConfigs[i];
            float delta = angleDelta(angle, cfg.rotationY);
            cfg.rotationY = angle;
            mat3PreRotateY(cfg.rotMatrix, delta);
            m_canvases[i]->SetRotationMatrix(cfg.rotMatrix);
        };
        if (plotIndex < 0) {
            for (int i = 0; i < (int)m_plotConfigs.size(); i++)
                applyOne(i);
            if (!animated)
                LogActionThrottled("rotY_all",
                    wxString::Format("Rotate Y %d° on (all plots)", (int)angle));
            return;
        }
        if (plotIndex >= (int)m_plotConfigs.size()) return;
        applyOne(plotIndex);
        if (!animated) LogActionThrottled(wxString::Format("rotY_%d", plotIndex),
            wxString::Format("Rotate Y %d° on %s", (int)angle, PlotLoc(plotIndex)));
      };

    m_controlPanel->onRotationXChanged = [this](int plotIndex, float angle, bool animated) {
        auto applyOne = [&](int i) {
            if (i < 0 || i >= (int)m_plotConfigs.size() || i >= (int)m_canvases.size()) return;
            auto& cfg = m_plotConfigs[i];
            float delta = angleDelta(angle, cfg.rotationX);
            cfg.rotationX = angle;
            mat3PreRotateX(cfg.rotMatrix, delta);
            m_canvases[i]->SetRotationMatrix(cfg.rotMatrix);
        };
        if (plotIndex < 0) {
            for (int i = 0; i < (int)m_plotConfigs.size(); i++)
                applyOne(i);
            if (!animated)
                LogActionThrottled("rotX_all",
                    wxString::Format("Rotate X %d° on (all plots)", (int)angle));
            return;
        }
        if (plotIndex >= (int)m_plotConfigs.size()) return;
        applyOne(plotIndex);
        if (!animated) LogActionThrottled(wxString::Format("rotX_%d", plotIndex),
            wxString::Format("Rotate X %d° on %s", (int)angle, PlotLoc(plotIndex)));
      };

    m_controlPanel->onRotationZChanged = [this](int plotIndex, float angle, bool animated) {
        auto applyOne = [&](int i) {
            if (i < 0 || i >= (int)m_plotConfigs.size() || i >= (int)m_canvases.size()) return;
            auto& cfg = m_plotConfigs[i];
            float delta = angleDelta(angle, cfg.rotationZ);
            cfg.rotationZ = angle;
            mat3PreRotateZ(cfg.rotMatrix, delta);
            m_canvases[i]->SetRotationMatrix(cfg.rotMatrix);
        };
        if (plotIndex < 0) {
            for (int i = 0; i < (int)m_plotConfigs.size(); i++)
                applyOne(i);
            if (!animated)
                LogActionThrottled("rotZ_all",
                    wxString::Format("Rotate Z %d° on (all plots)", (int)angle));
            return;
        }
        if (plotIndex >= (int)m_plotConfigs.size()) return;
        applyOne(plotIndex);
        if (!animated) LogActionThrottled(wxString::Format("rotZ_%d", plotIndex),
            wxString::Format("Rotate Z %d° on %s", (int)angle, PlotLoc(plotIndex)));
      };

    m_controlPanel->onRotationZeroed = [this](int plotIndex, bool zeroY, bool zeroX, bool zeroZ) {
        auto applyOne = [&](int i) {
            if (i < 0 || i >= (int)m_plotConfigs.size() || i >= (int)m_canvases.size()) return;
            auto& cfg = m_plotConfigs[i];
            if (zeroY) cfg.rotationY = 0.0f;
            if (zeroX) cfg.rotationX = 0.0f;
            if (zeroZ) cfg.rotationZ = 0.0f;
              // Rebuild matrix from remaining axis value(s)
            mat3Identity(cfg.rotMatrix);
            if (cfg.rotationZ != 0.0f) mat3PreRotateZ(cfg.rotMatrix, cfg.rotationZ);
            if (cfg.rotationX != 0.0f) mat3PreRotateX(cfg.rotMatrix, cfg.rotationX);
            if (cfg.rotationY != 0.0f) mat3PreRotateY(cfg.rotMatrix, cfg.rotationY);
            m_canvases[i]->SetRotationMatrix(cfg.rotMatrix);
            m_controlPanel->SetPlotConfig(i, cfg);
        };
        if (plotIndex < 0) {
            for (int i = 0; i < (int)m_plotConfigs.size(); i++)
                applyOne(i);
            LogAction("Reset rotation on (all plots)");
            return;
        }
        if (plotIndex >= (int)m_plotConfigs.size()) return;
        applyOne(plotIndex);
        LogAction(wxString::Format("Reset rotation on %s", PlotLoc(plotIndex)));
      };
    m_controlPanel->onSpinRockChanged = [this](int plotIndex, int axis, bool spinning, bool rocking) {
        const char* ax = (axis == 1) ? "X" : (axis == 2) ? "Z" : "Y";
        wxString loc = (plotIndex < 0) ? " (all plots)" : (" " + PlotLoc(plotIndex));
        if (spinning || rocking) {
            LogAction(wxString::FromUTF8(ax) + " rotation " + (rocking ? "rock on" : "spin on") + loc);
         } else {
            LogAction(wxString::FromUTF8(ax) + " rotation stopped" + loc);
         }
     };
    m_controlPanel->onShowUnselectedChanged = [this](int plotIndex, bool show) {
        auto applyOne = [&](int i) {
            if (i < 0 || i >= (int)m_plotConfigs.size() || i >= (int)m_canvases.size()) return;
            m_plotConfigs[i].showUnselected = show;
            m_canvases[i]->SetShowUnselected(show);
        };
        if (plotIndex < 0) {
            for (int i = 0; i < (int)m_plotConfigs.size(); i++) {
                applyOne(i);
                m_controlPanel->SetPlotConfig(i, m_plotConfigs[i]);
            }
            LogAction(wxString::Format("Show unselected on (all plots): %s", show ? "on" : "off"));
            return;
        }
        if (plotIndex >= (int)m_plotConfigs.size()) return;
        applyOne(plotIndex);
        LogAction(wxString::Format("Show unselected on %s: %s",
            PlotLoc(plotIndex), show ? "on" : "off"));
       };

    m_controlPanel->onGridLinesChanged = [this](int plotIndex, bool show) {
        auto applyOne = [&](int i) {
            if (i < 0 || i >= (int)m_plotConfigs.size() || i >= (int)m_canvases.size()) return;
            m_plotConfigs[i].showGridLines = show;
            m_canvases[i]->SetShowGridLines(show);
        };
        if (plotIndex < 0) {
            for (int i = 0; i < (int)m_plotConfigs.size(); i++) {
                applyOne(i);
                m_controlPanel->SetPlotConfig(i, m_plotConfigs[i]);
            }
            LogAction(wxString::Format("Grid lines on (all plots): %s", show ? "on" : "off"));
            return;
        }
        if (plotIndex >= (int)m_plotConfigs.size()) return;
        applyOne(plotIndex);
        LogAction(wxString::Format("Grid lines on %s: %s",
            PlotLoc(plotIndex), show ? "on" : "off"));
       };

    m_controlPanel->onShowHistogramsChanged = [this](int plotIndex, bool show) {
        auto applyOne = [&](int i) {
            if (i < 0 || i >= (int)m_plotConfigs.size() || i >= (int)m_canvases.size()) return;
            m_plotConfigs[i].showHistograms = show;
            m_canvases[i]->SetShowHistograms(show);
        };
        if (plotIndex < 0) {
            for (int i = 0; i < (int)m_plotConfigs.size(); i++) {
                applyOne(i);
                m_controlPanel->SetPlotConfig(i, m_plotConfigs[i]);
            }
            LogAction(wxString::Format("Histograms on (all plots): %s", show ? "on" : "off"));
            return;
        }
        if (plotIndex >= (int)m_plotConfigs.size()) return;
        applyOne(plotIndex);
        LogAction(wxString::Format("Histograms on %s: %s",
            PlotLoc(plotIndex), show ? "on" : "off"));
       };

    m_controlPanel->onGlobalTooltipChanged = [this](bool show) {
        m_globalTooltip = show;
        for (auto* c : m_canvases)
            c->SetShowTooltip(show);
        if (!show) HideAllTooltips();
        LogAction(wxString::Format("Hover details: %s", show ? "on" : "off"));
       };

       // Per-plot rendering callbacks
    m_controlPanel->onPointSizeChanged = [this](int plotIndex, float size) {
        if (plotIndex < 0 || plotIndex >= (int)m_plotConfigs.size()) return;
        m_plotConfigs[plotIndex].pointSize = size;
        m_canvases[plotIndex]->SetPointSize(size);
        LogActionThrottled(wxString::Format("ptsz_%d", plotIndex),
            wxString::Format("Point size %.1f on %s", size, PlotLoc(plotIndex)));
       };

    m_controlPanel->onOpacityChanged = [this](int plotIndex, float alpha) {
        auto applyOne = [&](int i) {
            if (i < 0 || i >= (int)m_plotConfigs.size() || i >= (int)m_canvases.size()) return;
            m_plotConfigs[i].opacity = alpha;
            m_canvases[i]->SetOpacity(alpha);
        };
        if (plotIndex < 0) {
            for (int i = 0; i < (int)m_plotConfigs.size(); i++) {
                applyOne(i);
                m_controlPanel->SetPlotConfig(i, m_plotConfigs[i]);
            }
            LogActionThrottled("op_all",
                wxString::Format("Opacity %d%% on (all plots)", (int)(alpha * 100)));
            return;
        }
        if (plotIndex >= (int)m_plotConfigs.size()) return;
        applyOne(plotIndex);
        LogActionThrottled(wxString::Format("op_%d", plotIndex),
            wxString::Format("Opacity %d%% on %s", (int)(alpha * 100), PlotLoc(plotIndex)));
       };

    m_controlPanel->onHistBinsChanged = [this](int plotIndex, int bins) {
        if (plotIndex < 0 || plotIndex >= (int)m_plotConfigs.size()) return;
        m_plotConfigs[plotIndex].histBins = bins;
        m_canvases[plotIndex]->SetHistBins(bins);
        LogActionThrottled(wxString::Format("hb_%d", plotIndex),
            wxString::Format("Hist bins %d on %s", bins, PlotLoc(plotIndex)));
       };

    m_controlPanel->onTabSelected = [this](int plotIndex) {
        SetActivePlot(plotIndex);
        if (plotIndex >= 0 && plotIndex < (int)m_plotConfigs.size())
            LogAction(wxString::Format("Active plot: %s", PlotLoc(plotIndex)));
    };

    m_controlPanel->onAllSelected = [this]() {
        HighlightAllPlots();
        LogAction("All plots highlighted");
    };

    // Global callbacks (from "All" tab) — apply to all plots and update configs
    m_controlPanel->onGlobalPointSizeChanged = [this](float size) {
        for (int i = 0; i < (int)m_canvases.size(); i++) {
            m_plotConfigs[i].pointSize = size;
            m_canvases[i]->SetPointSize(size);
         }
        LogActionThrottled("gptsz",
            wxString::Format("Point size %.1f (all plots)", size));
        };


     m_controlPanel->onGlobalHistBinsChanged = [this](int bins) {
        for (int i = 0; i < (int)m_canvases.size(); i++) {
            m_plotConfigs[i].histBins = bins;
            m_canvases[i]->SetHistBins(bins);
         }
        LogActionThrottled("ghb",
            wxString::Format("Hist bins %d (all plots)", bins));
        };

     m_controlPanel->onColorMapChanged = [this](int colormap, int colorVar, bool reversed) {
        m_colorMap = static_cast<ColorMapType>(colormap);
        m_colorVariable = colorVar;
        m_colorMapReversed = reversed;
        bool additive = (m_colorMap == ColorMapType::Default);
          // Reset brush 0 to vertex/colormap mode so the colormap takes effect
        m_brushColors[0].useVertexColor = true;
          // Upload brush params FIRST (so useVertexColor flag is current)
        for (auto* c : m_canvases) {
            c->SetBrushColors(m_brushColors);
            c->SetUseAdditiveBlending(additive);
            c->SetColorMap(colormap, colorVar, reversed);
         }
          // Then rebuild plots with colormap-colored vertex data
        UpdateAllPlots();
        wxString byVar = colorVar == 0 ? "density" : ColName(static_cast<size_t>(colorVar));
        LogAction(wxString::Format("Colormap: %s, color by %s%s",
            ColorMapName(static_cast<ColorMapType>(colormap)),
            byVar, reversed ? ", reversed" : ""));
        };

    m_controlPanel->onAdditiveSelectedChanged = [this](bool additive) {
        m_additiveSelected = additive;
        for (auto* c : m_canvases) c->SetAdditiveSelected(additive);
        LogAction(wxString::Format("Additive blending (selected): %s",
            additive ? "on" : "off"));
        };

    m_controlPanel->onBackgroundChanged = [this](float brightness) {
        m_bgBrightness = brightness;
        for (auto* c : m_canvases) c->SetBackground(brightness);
        LogActionThrottled("bg",
            wxString::Format("Background brightness %.0f%%", brightness * 100));
        };

    m_controlPanel->onDeferRedrawsChanged = [this](bool defer) {
        for (auto* c : m_canvases) c->SetDeferRedraws(defer);
        LogAction(wxString::Format("Defer redraws: %s", defer ? "on" : "off"));
        };

    m_controlPanel->onClearSelection = [this]() {
        ClearAllSelections();
    };

    m_controlPanel->onInvertSelection = [this]() {
        InvertAllSelections();
    };

    m_controlPanel->onKillSelected = [this]() {
        KillSelectedPoints();
    };

    m_controlPanel->onSaveData = [this](bool selectedOnly) {
        OnSave(selectedOnly);
    };

    m_controlPanel->onBrushChanged = [this](int brushIndex) {
           // Brush 0 controls unselected appearance; brushes 1-7 are selection brushes
           // Active brush for selection: brush 0 maps to 1 (can't select with brush 0)
        m_activeBrush = (brushIndex == 0) ? 1 : brushIndex;
        LogAction(wxString::Format("Active brush: %d%s",
            m_activeBrush, brushIndex == 0 ? " (unselected points)" : ""));
         };

     m_controlPanel->onBrushReset = [this](int brushIndex) {
        if (brushIndex >= 0 && brushIndex < (int)m_brushColors.size()) {
            if (brushIndex == 0) {
                 // Reset brush 0 to vertex/colormap mode
                m_brushColors[0] = {0.15f, 0.4f, 1.0f, 1.0f, SYMBOL_CIRCLE, 0.0f, 0.0f, true};
              } else {
                  // Reset selection brush to default
                 int di = brushIndex - 1;
                 m_brushColors[brushIndex] = {
                     kDefaultBrushes[di].r, kDefaultBrushes[di].g, kDefaultBrushes[di].b,
                     1.0f, di % SYMBOL_COUNT, 0.0f, 0.0f, false};
              }
            for (auto* c : m_canvases)
                c->SetBrushColors(m_brushColors);
          }
        LogAction(wxString::Format("Reset brush %d to default", brushIndex));
      };

    m_controlPanel->onBrushColorEdited = [this](int brushIndex, float r, float g, float b, float a) {
        if (brushIndex >= 0 && brushIndex < (int)m_brushColors.size()) {
            int sym = m_brushColors[brushIndex].symbol;
            float sizeOff = m_brushColors[brushIndex].sizeOffset;
            float opOff = m_brushColors[brushIndex].opacityOffset;
            // When user explicitly picks a color, disable vertex color mode
            m_brushColors[brushIndex] = {r, g, b, a, sym, sizeOff, opOff, false};
            for (auto* c : m_canvases)
                c->SetBrushColors(m_brushColors);
        }
        LogAction(wxString::Format("Brush %d color: (%.2f, %.2f, %.2f, %.2f)",
            brushIndex, r, g, b, a));
    };

    m_controlPanel->onBrushSymbolChanged = [this](int brushIndex, int symbol) {
        if (brushIndex >= 0 && brushIndex < (int)m_brushColors.size()) {
            m_brushColors[brushIndex].symbol = symbol;
            for (auto* c : m_canvases)
                c->SetBrushColors(m_brushColors);
         }
        LogAction(wxString::Format("Brush %d symbol: %s", brushIndex,
            SymbolName(symbol)));
        };

    m_controlPanel->onBrushSizeOffsetChanged = [this](int brushIndex, float offset) {
        if (brushIndex >= 0 && brushIndex < (int)m_brushColors.size()) {
            m_brushColors[brushIndex].sizeOffset = offset;
            for (auto* c : m_canvases)
                c->SetBrushColors(m_brushColors);
         }
        LogActionThrottled(wxString::Format("bsz_%d", brushIndex),
            wxString::Format("Brush %d size offset %+.1f", brushIndex, offset));
        };

    m_controlPanel->onBrushOpacityOffsetChanged = [this](int brushIndex, float offset) {
        if (brushIndex >= 0 && brushIndex < (int)m_brushColors.size()) {
            m_brushColors[brushIndex].opacityOffset = offset;
            for (auto* c : m_canvases)
                c->SetBrushColors(m_brushColors);
         }
        LogActionThrottled(wxString::Format("bop_%d", brushIndex),
            wxString::Format("Brush %d opacity offset %+.1f", brushIndex, offset));
        };

    RebuildGrid();
}

void MainFrame::RebuildGrid() {
    // Clean up old tooltips
    for (auto* tt : m_tooltips) tt->Destroy();
    m_tooltips.clear();
    m_hoveredDataRow = -1;

    m_gridPanel->DestroyChildren();
    m_canvases.clear();
    m_plotWidgets.clear();

    // Initialize proportions (reset to uniform if dimensions changed)
    if ((int)m_colWidths.size() != m_gridCols)
        m_colWidths.assign(m_gridCols, 1.0 / m_gridCols);
    if ((int)m_rowHeights.size() != m_gridRows)
        m_rowHeights.assign(m_gridRows, 1.0 / m_gridRows);

    int numPlots = m_gridRows * m_gridCols;
    m_plotConfigs.resize(numPlots);
    m_canvases.resize(numPlots);
    m_plotWidgets.resize(numPlots);

    wxFont tickFont(7, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL);
    wxColour tickTextColor(130, 140, 160);
    wxColour bgColor(30, 30, 40);

    for (int i = 0; i < numPlots; i++) {
        auto& pw = m_plotWidgets[i];
        auto* cellPanel = new wxPanel(m_gridPanel);
        cellPanel->SetBackgroundColour(bgColor);
        pw.cellPanel = cellPanel;
        auto* cellSizer = new wxBoxSizer(wxHORIZONTAL);

        // Left column: margin + Y label + Y tick panel
        auto* leftSizer = new wxBoxSizer(wxHORIZONTAL);

        pw.yLabel = new VerticalLabel(cellPanel);
        leftSizer->Add(pw.yLabel, 0, wxEXPAND | wxLEFT, 4);

        // Y tick panel: manually positioned labels
        pw.yTickPanel = new wxPanel(cellPanel, wxID_ANY, wxDefaultPosition, wxSize(38, -1));
        pw.yTickPanel->SetMinSize(wxSize(38, -1));
        pw.yTickPanel->SetBackgroundColour(bgColor);
        for (int t = 0; t < MAX_NICE_TICKS; t++) {
            auto* tickLabel = new wxStaticText(pw.yTickPanel, wxID_ANY, "",
                wxDefaultPosition, wxDefaultSize, wxALIGN_RIGHT | wxST_NO_AUTORESIZE);
            tickLabel->SetFont(tickFont);
            tickLabel->SetForegroundColour(tickTextColor);
            tickLabel->SetBackgroundColour(bgColor);
            tickLabel->Hide();
            pw.yTicks[t] = tickLabel;
        }
        leftSizer->Add(pw.yTickPanel, 0, wxEXPAND);

        cellSizer->Add(leftSizer, 0, wxEXPAND);

        // Right side: canvas (with right margin) + X tick panel + X label
        auto* rightSizer = new wxBoxSizer(wxVERTICAL);

        // Top margin for overflow arrow
        pw.topMargin = new wxPanel(cellPanel, wxID_ANY, wxDefaultPosition, wxSize(-1, 14));
        pw.topMargin->SetMinSize(wxSize(-1, 14));
        pw.topMargin->SetBackgroundColour(bgColor);
        rightSizer->Add(pw.topMargin, 0, wxEXPAND);

        // Canvas row: canvas + right margin for overflow arrow
        auto* canvasRow = new wxBoxSizer(wxHORIZONTAL);
        auto* canvas = new WebGPUCanvas(cellPanel, &m_gpuContext, i);
        canvas->SetShowTooltip(m_globalTooltip);
        m_canvases[i] = canvas;
        canvasRow->Add(canvas, 1, wxEXPAND);
        pw.rightMargin = new wxPanel(cellPanel, wxID_ANY, wxDefaultPosition, wxSize(16, -1));
        pw.rightMargin->SetMinSize(wxSize(16, -1));
        pw.rightMargin->SetBackgroundColour(bgColor);
        canvasRow->Add(pw.rightMargin, 0, wxEXPAND);
        rightSizer->Add(canvasRow, 1, wxEXPAND);

        // Overflow arrow indicators (children of cellPanel, positioned at canvas edges)
        wxColour arrowColor(255, 80, 80);
        auto makeArrow = [&](const wxString& label) {
            auto* arrow = new wxStaticText(cellPanel, wxID_ANY, label,
                wxDefaultPosition, wxDefaultSize, wxALIGN_CENTRE_HORIZONTAL | wxST_NO_AUTORESIZE);
            arrow->SetForegroundColour(arrowColor);
            arrow->SetBackgroundColour(bgColor);
            auto arrowFont = arrow->GetFont();
            arrowFont.SetPointSize(arrowFont.GetPointSize() - 1);
            arrow->SetFont(arrowFont);
            arrow->Hide();
            return arrow;
        };
        pw.arrowLeft   = makeArrow("\xe2\x97\x80");  // ◀
        pw.arrowRight  = makeArrow("\xe2\x96\xb6");  // ▶
        pw.arrowTop    = makeArrow("\xe2\x96\xb2");  // ▲
        pw.arrowBottom = makeArrow("\xe2\x96\xbc");  // ▼

        // X tick panel: manually positioned labels
        pw.xTickPanel = new wxPanel(cellPanel, wxID_ANY, wxDefaultPosition, wxSize(-1, 14));
        pw.xTickPanel->SetMinSize(wxSize(-1, 14));
        pw.xTickPanel->SetBackgroundColour(bgColor);
        for (int t = 0; t < MAX_NICE_TICKS; t++) {
            auto* tickLabel = new wxStaticText(pw.xTickPanel, wxID_ANY, "",
                wxDefaultPosition, wxDefaultSize, wxST_NO_AUTORESIZE);
            tickLabel->SetFont(tickFont);
            tickLabel->SetForegroundColour(tickTextColor);
            tickLabel->SetBackgroundColour(bgColor);
            tickLabel->Hide();
            pw.xTicks[t] = tickLabel;
        }
        rightSizer->AddSpacer(4);
        rightSizer->Add(pw.xTickPanel, 0, wxEXPAND);

        // X axis label
        pw.xLabel = new wxStaticText(cellPanel, wxID_ANY, "",
            wxDefaultPosition, wxSize(-1, 14),
            wxALIGN_CENTRE_HORIZONTAL | wxST_NO_AUTORESIZE);
        pw.xLabel->SetForegroundColour(wxColour(160, 170, 200));
        auto xFont = pw.xLabel->GetFont();
        xFont.SetPointSize(xFont.GetPointSize() - 1);
        pw.xLabel->SetFont(xFont);
        pw.xLabel->SetBackgroundColour(bgColor);
        rightSizer->Add(pw.xLabel, 0, wxEXPAND | wxBOTTOM, 4);

        // Click on axis labels to change variable
        pw.xLabel->SetCursor(wxCursor(wxCURSOR_HAND));
        pw.xLabel->Bind(wxEVT_LEFT_DOWN, [this, i](wxMouseEvent&) {
            SetActivePlot(i);
            const auto& ds = m_dataManager.dataset();
            if (ds.numCols == 0) return;
            wxMenu menu;
            for (size_t c = 0; c < ds.numCols; c++)
                menu.Append(static_cast<int>(c), wxString::FromUTF8(ds.columnLabels[c]));
            menu.Bind(wxEVT_MENU, [this, i](wxCommandEvent& evt) {
                int col = evt.GetId();
                m_plotConfigs[i].xCol = static_cast<size_t>(col);
                m_plotConfigs[i].xNorm = DefaultNormForColumn(col);
                UpdatePlot(i);
                m_controlPanel->SetPlotConfig(i, m_plotConfigs[i]);
            });
            m_plotWidgets[i].xLabel->PopupMenu(&menu);
        });
        pw.yLabel->SetCursor(wxCursor(wxCURSOR_HAND));
        pw.yLabel->Bind(wxEVT_LEFT_DOWN, [this, i](wxMouseEvent&) {
            SetActivePlot(i);
            const auto& ds = m_dataManager.dataset();
            if (ds.numCols == 0) return;
            wxMenu menu;
            for (size_t c = 0; c < ds.numCols; c++)
                menu.Append(static_cast<int>(c), wxString::FromUTF8(ds.columnLabels[c]));
            menu.Bind(wxEVT_MENU, [this, i](wxCommandEvent& evt) {
                int col = evt.GetId();
                m_plotConfigs[i].yCol = static_cast<size_t>(col);
                m_plotConfigs[i].yNorm = DefaultNormForColumn(col);
                UpdatePlot(i);
                m_controlPanel->SetPlotConfig(i, m_plotConfigs[i]);
            });
            m_plotWidgets[i].yLabel->PopupMenu(&menu);
        });

        cellSizer->Add(rightSizer, 1, wxEXPAND);
        cellPanel->SetSizer(cellSizer);

        // Wire callbacks
        canvas->onBrushRect = [this](int pi, float x0, float y0, float x1, float y1, int mode) {
            HandleBrushRect(pi, x0, y0, x1, y1, mode);
        };
        canvas->onSelectionDoubleClick = [this, i](int) {
            wxMenu menu;
            auto makeSwatch = [](float r, float g, float b, int sz = 16) {
                wxBitmap bmp(sz, sz);
                wxMemoryDC dc(bmp);
                dc.SetBrush(wxBrush(wxColour(
                    static_cast<unsigned char>(r * 255),
                    static_cast<unsigned char>(g * 255),
                    static_cast<unsigned char>(b * 255))));
                dc.SetPen(wxPen(wxColour(80, 80, 80)));
                dc.DrawRectangle(0, 0, sz, sz);
                dc.SelectObject(wxNullBitmap);
                return bmp;
            };
            for (int b = 0; b < (int)m_brushColors.size() && b < 8; b++) {
                wxString label;
                if (b == 0)
                    label = "0  Unselected";
                else
                    label = wxString::Format("%d  %s", b, kDefaultBrushes[b - 1].name);
                auto* item = new wxMenuItem(&menu, b, label);
                item->SetBitmap(makeSwatch(m_brushColors[b].r, m_brushColors[b].g, m_brushColors[b].b));
                menu.Append(item);
            }
            menu.Bind(wxEVT_MENU, [this](wxCommandEvent& evt) {
                int brush = evt.GetId();
                m_controlPanel->SelectBrush(brush);
                m_activeBrush = (brush == 0) ? 1 : brush;
            });
            m_canvases[i]->PopupMenu(&menu);
        };
        canvas->onClearRequested = [this]() { ClearAllSelections(); };
        canvas->onInvertRequested = [this]() { InvertAllSelections(); };
        canvas->onKillRequested = [this]() { KillSelectedPoints(); };
        canvas->onToggleUnselected = [this]() {
             // Toggle globally across all plots
            bool newState = !m_plotConfigs[0].showUnselected;
            for (int j = 0; j < (int)m_canvases.size(); j++) {
                m_plotConfigs[j].showUnselected = newState;
                m_canvases[j]->SetShowUnselected(newState);
             }
            if (m_activePlot >= 0 && m_activePlot < (int)m_plotConfigs.size())
                m_controlPanel->SetPlotConfig(m_activePlot, m_plotConfigs[m_activePlot]);
            LogAction(wxString::Format("Show unselected: %s",
                newState ? "on" : "off"));
         };

        // Linked axis view: propagate pan/zoom to plots sharing locked variables
        canvas->onViewChanged = [this](int pi, ViewChangeKind kind,
                                       float panX, float panY, float zoomX, float zoomY) {
            if (pi < 0 || pi >= (int)m_plotConfigs.size()) return;
            SetActivePlot(pi);
            const char* op = "Pan";
            switch (kind) {
                case ViewChangeKind::Zoom:   op = "Zoom"; break;
                case ViewChangeKind::ScaleX: op = "Scale X"; break;
                case ViewChangeKind::ScaleY: op = "Scale Y"; break;
                case ViewChangeKind::Pan:    op = "Pan"; break;
            }
            LogViewChange(pi, op, true);
            auto& srcCfg = m_plotConfigs[pi];

            for (int j = 0; j < (int)m_canvases.size(); j++) {
                if (j == pi) continue;
                auto& dstCfg = m_plotConfigs[j];
                bool needsUpdate = false;
                float dstPanX = m_canvases[j]->GetPanX();
                float dstPanY = m_canvases[j]->GetPanY();
                float dstZoomX = m_canvases[j]->GetZoomX();
                float dstZoomY = m_canvases[j]->GetZoomY();

                // If source X is locked, sync only the matching axis
                if (srcCfg.xLocked) {
                    if (dstCfg.xCol == srcCfg.xCol) {
                        dstPanX = panX; dstZoomX = zoomX; needsUpdate = true;
                    } else if (dstCfg.yCol == srcCfg.xCol) {
                        dstPanY = panX; dstZoomY = zoomX; needsUpdate = true;
                    }
                }
                // If source Y is locked, sync only the matching axis
                if (srcCfg.yLocked) {
                    if (dstCfg.yCol == srcCfg.yCol) {
                        dstPanY = panY; dstZoomY = zoomY; needsUpdate = true;
                    } else if (dstCfg.xCol == srcCfg.yCol) {
                        dstPanX = panY; dstZoomX = zoomY; needsUpdate = true;
                    }
                }

                if (needsUpdate)
                    m_canvases[j]->SetPanZoom(dstPanX, dstPanY, dstZoomX, dstZoomY);
            }
        };

        // Show selection box coordinates in status bar during drag
        canvas->onSelectionDrag = [this](int pi, float x0, float y0, float x1, float y1) {
            if (pi < 0 || pi >= (int)m_plotConfigs.size()) return;
            auto& cfg = m_plotConfigs[pi];
            const auto& ds = m_dataManager.dataset();
            if (ds.numCols == 0) return;

            float xDataMin, xDataMax, yDataMin, yDataMax;
            ds.columnRange(cfg.xCol, xDataMin, xDataMax);
            ds.columnRange(cfg.yCol, yDataMin, yDataMax);
            float xRange = xDataMax - xDataMin; if (xRange == 0) xRange = 1;
            float yRange = yDataMax - yDataMin; if (yRange == 0) yRange = 1;

            float dLeft   = xDataMin + ((x0 + 0.9f) / 1.8f) * xRange;
            float dRight  = xDataMin + ((x1 + 0.9f) / 1.8f) * xRange;
            float dBottom = yDataMin + ((y0 + 0.9f) / 1.8f) * yRange;
            float dTop    = yDataMin + ((y1 + 0.9f) / 1.8f) * yRange;

            // Format boundary values, showing category strings for categorical axes
            auto fmtVal = [&](float val, size_t col) -> wxString {
                if (col < ds.columnMeta.size() && ds.columnMeta[col].isCategorical) {
                    const auto& cats = ds.columnMeta[col].categories;
                    if (!cats.empty()) {
                        int idx = std::max(0, std::min(static_cast<int>(std::round(val)),
                                                       static_cast<int>(cats.size()) - 1));
                        return wxString::FromUTF8(cats[idx]);
                    }
                }
                return wxString::Format("%.4g", val);
            };

            int selCount = 0;
            for (int s : m_selection) if (s > 0) selCount++;
            float pct = ds.numRows > 0 ? (100.0f * selCount / ds.numRows) : 0;
            SetStatusText(m_dataStatusText + wxString::Format("  |  Selection: X [%s, %s]  Y [%s, %s]  |  %d / %zu (%.1f%%)",
                                            fmtVal(dLeft, cfg.xCol), fmtVal(dRight, cfg.xCol),
                                            fmtVal(dBottom, cfg.yCol), fmtVal(dTop, cfg.yCol),
                                            selCount, ds.numRows, pct));
            if (auto* sb = GetStatusBar())
                sb->Update();
        };

        canvas->SetBrushColors(m_brushColors);
        canvas->SetAdditiveSelected(m_additiveSelected);
        canvas->onResetViewRequested = [this, i]() {
            m_canvases[i]->ResetView();
            m_plotConfigs[i].rotationY = 0.0f;
            m_plotConfigs[i].rotationX = 0.0f;
            m_plotConfigs[i].rotationZ = 0.0f;
            mat3Identity(m_plotConfigs[i].rotMatrix);
            m_controlPanel->StopSpinRock(i);
            m_controlPanel->SetPlotConfig(i, m_plotConfigs[i]);
            LogViewChange(i, "Reset view", false);
        };
        canvas->onResetAllViewsRequested = [this]() {
            for (int j = 0; j < (int)m_canvases.size(); j++) {
                m_canvases[j]->ResetView();
                m_plotConfigs[j].rotationY = 0.0f;
                m_plotConfigs[j].rotationX = 0.0f;
                m_plotConfigs[j].rotationZ = 0.0f;
                mat3Identity(m_plotConfigs[j].rotMatrix);
                m_controlPanel->StopSpinRock(j);
                m_controlPanel->SetPlotConfig(j, m_plotConfigs[j]);
            }
            LogAction("Reset all views");
        };

        // Create tooltip popup for this canvas
        m_tooltips.push_back(new PointTooltip(this));

        canvas->onTooltipToggled = [this](int pi, bool show) {
            m_globalTooltip = show;
            for (auto* c : m_canvases)
                c->SetShowTooltip(show);
            m_controlPanel->SetGlobalTooltip(show);
            if (!show) HideAllTooltips();
            LogAction(wxString::Format("Hover details: %s", show ? "on" : "off"));
        };

        // Tooltip hover callback
        canvas->onPointHover = [this](int pi, int dataRow, int sx, int sy) {
            if (dataRow < 0) {
                HideAllTooltips();
                m_hoveredDataRow = -1;
                return;
            }
            const auto& ds = m_dataManager.dataset();
            if (dataRow >= (int)ds.numRows) return;
            m_hoveredDataRow = dataRow;
            wxString text = BuildTooltipText(dataRow);

            std::vector<PointImage> pointImages;
            m_dataManager.readPointImages(static_cast<size_t>(dataRow), pointImages);

            if (pi >= 0 && pi < (int)m_tooltips.size()) {
                wxPoint screenPos = m_canvases[pi]->ClientToScreen(wxPoint(sx, sy));
                m_tooltips[pi]->ShowAt(text, screenPos, pointImages);
            }
            for (int j = 0; j < (int)m_tooltips.size(); j++) {
                if (j != pi) m_tooltips[j]->Hide();
            }
        };

        // Viewport change callback: compute nice ticks, update labels and grid lines
        canvas->onViewportChanged = [this](int pi, float vxMin, float vxMax, float vyMin, float vyMax) {
            if (pi < 0 || pi >= (int)m_plotWidgets.size()) return;
            if (pi >= (int)m_plotConfigs.size() || pi >= (int)m_canvases.size()) return;
            auto& pw2 = m_plotWidgets[pi];
            auto& cfg = m_plotConfigs[pi];
            const auto& ds = m_dataManager.dataset();
            if (ds.numCols == 0) return;

            float xDataMin, xDataMax, yDataMin, yDataMax;
            ds.columnRange(cfg.xCol, xDataMin, xDataMax);
            ds.columnRange(cfg.yCol, yDataMin, yDataMax);
            float xRange = xDataMax - xDataMin;
            float yRange = yDataMax - yDataMin;
            if (xRange == 0.0f) xRange = 1.0f;
            if (yRange == 0.0f) yRange = 1.0f;

            // Map normalized coords to data space
            auto normToDataX = [&](float normX) {
                return xDataMin + ((normX + 0.9f) / 1.8f) * xRange;
            };
            auto normToDataY = [&](float normY) {
                return yDataMin + ((normY + 0.9f) / 1.8f) * yRange;
            };
            // Map data space back to normalized coords
            auto dataToNormX = [&](float dataX) {
                return ((dataX - xDataMin) / xRange) * 1.8f - 0.9f;
            };
            auto dataToNormY = [&](float dataY) {
                return ((dataY - yDataMin) / yRange) * 1.8f - 0.9f;
            };

            float viewW = vxMax - vxMin;
            float viewH = vyMax - vyMin;

            // Compute nice ticks in data space for visible range
            float visDataXMin = normToDataX(vxMin);
            float visDataXMax = normToDataX(vxMax);
            float visDataYMin = normToDataY(vyMin);
            float visDataYMax = normToDataY(vyMax);

            bool xCat = cfg.xCol < ds.columnMeta.size() && ds.columnMeta[cfg.xCol].isCategorical;
            bool yCat = cfg.yCol < ds.columnMeta.size() && ds.columnMeta[cfg.yCol].isCategorical;

            // Helper: truncate long category strings for tick labels
            auto truncate = [](const std::string& s, size_t maxLen) -> std::string {
                if (s.size() <= maxLen) return s;
                return s.substr(0, maxLen - 1) + "\xe2\x80\xa6"; // UTF-8 ellipsis
            };

            // Helper: get tick label for a data value (categorical or numeric)
            auto tickLabel = [&](float dataVal, bool isCat, const std::vector<std::string>& cats, size_t maxLen) -> wxString {
                if (isCat && !cats.empty()) {
                    int idx = std::max(0, std::min(static_cast<int>(std::round(dataVal)), static_cast<int>(cats.size()) - 1));
                    return wxString::FromUTF8(truncate(cats[idx], maxLen));
                }
                return formatCompact(dataVal);
            };

            // Compute ticks: categorical low-cardinality uses explicit integer positions
            auto xNiceTicks = computeNiceTicks(visDataXMin, visDataXMax, NUM_TICKS + 1);
            auto yNiceTicks = computeNiceTicks(visDataYMin, visDataYMax, NUM_TICKS + 1);
            std::vector<wxString> xTickLabels, yTickLabels;

            if (xCat) {
                const auto& xCats = ds.columnMeta[cfg.xCol].categories;
                if ((int)xCats.size() <= MAX_NICE_TICKS) {
                    // Low cardinality: explicit integer ticks 0..N-1
                    xNiceTicks.clear();
                    for (int i = 0; i < (int)xCats.size(); i++)
                        xNiceTicks.push_back(static_cast<float>(i));
                }
                for (float v : xNiceTicks)
                    xTickLabels.push_back(tickLabel(v, true, xCats, 8));
            } else {
                for (float v : xNiceTicks)
                    xTickLabels.push_back(formatCompact(v));
            }

            if (yCat) {
                const auto& yCats = ds.columnMeta[cfg.yCol].categories;
                if ((int)yCats.size() <= MAX_NICE_TICKS) {
                    yNiceTicks.clear();
                    for (int i = 0; i < (int)yCats.size(); i++)
                        yNiceTicks.push_back(static_cast<float>(i));
                }
                for (float v : yNiceTicks)
                    yTickLabels.push_back(tickLabel(v, true, yCats, 8));
            } else {
                for (float v : yNiceTicks)
                    yTickLabels.push_back(formatCompact(v));
            }

            // Map nice tick data values to clip space for grid lines
            std::vector<float> xClipPositions, yClipPositions;
            for (float dataX : xNiceTicks) {
                float normX = dataToNormX(dataX);
                float clipX = (normX - vxMin) / viewW * 2.0f - 1.0f;
                xClipPositions.push_back(clipX);
            }
            for (float dataY : yNiceTicks) {
                float normY = dataToNormY(dataY);
                float clipY = (normY - vyMin) / viewH * 2.0f - 1.0f;
                yClipPositions.push_back(clipY);
            }

            m_canvases[pi]->SetGridLinePositions(xClipPositions, yClipPositions);

            // Use the canvas size and position as reference
            wxSize canvasSize = m_canvases[pi]->GetClientSize();
            int canvasW = canvasSize.GetWidth();
            int canvasH = canvasSize.GetHeight();
            if (canvasW < 10 || canvasH < 10) return;

            // Get canvas position relative to its cell panel to align tick labels
            wxPoint canvasPos = m_canvases[pi]->GetPosition();
            wxWindow* w = m_canvases[pi]->GetParent();
            while (w && w != pw2.cellPanel && w->GetParent() != pw2.cellPanel) {
                wxPoint parentPos = w->GetPosition();
                canvasPos.x += parentPos.x;
                canvasPos.y += parentPos.y;
                w = w->GetParent();
            }
            int canvasTopY = canvasPos.y;

            // Position X tick labels at grid line pixel positions
            for (int t = 0; t < MAX_NICE_TICKS; t++) {
                if (t < (int)xNiceTicks.size() && t < (int)xClipPositions.size()) {
                    float clipX = xClipPositions[t];
                    if (clipX > -0.9f && clipX < 0.9f) {
                        int px = static_cast<int>((clipX + 1.0f) * 0.5f * canvasW);
                        pw2.xTicks[t]->SetLabel(xTickLabels[t]);
                        wxSize best = pw2.xTicks[t]->GetBestSize();
                        pw2.xTicks[t]->SetSize(best.GetWidth() + 4, best.GetHeight());
                        wxSize tsz = pw2.xTicks[t]->GetSize();
                        pw2.xTicks[t]->SetPosition(wxPoint(px - tsz.GetWidth() / 2, 0));
                        pw2.xTicks[t]->Show();
                    } else {
                        pw2.xTicks[t]->Hide();
                    }
                } else {
                    pw2.xTicks[t]->Hide();
                }
            }

            // Position Y tick labels at grid line pixel positions
            for (int t = 0; t < MAX_NICE_TICKS; t++) {
                if (t < (int)yNiceTicks.size() && t < (int)yClipPositions.size()) {
                    float clipY = yClipPositions[t];
                    if (clipY > -0.9f && clipY < 0.9f) {
                        int py = canvasTopY + static_cast<int>((1.0f - clipY) * 0.5f * canvasH);
                        pw2.yTicks[t]->SetLabel(yTickLabels[t]);
                        int labelH = pw2.yTicks[t]->GetBestSize().GetHeight();
                        pw2.yTicks[t]->SetSize(36, labelH);
                        pw2.yTicks[t]->SetPosition(wxPoint(0, py - labelH / 2));
                        pw2.yTicks[t]->Show();
                    } else {
                        pw2.yTicks[t]->Hide();
                    }
                } else {
                    pw2.yTicks[t]->Hide();
                }
            }
        };

        canvas->onOverflowChanged = [this](int pi, bool left, bool right, bool top, bool bottom) {
            if (pi < 0 || pi >= (int)m_plotWidgets.size()) return;
            if (pi >= (int)m_canvases.size()) return;
            auto& pw2 = m_plotWidgets[pi];

            pw2.arrowLeft->Show(left);
            pw2.arrowRight->Show(right);
            pw2.arrowTop->Show(top);
            pw2.arrowBottom->Show(bottom);

            PositionOverflowArrows(pi);
        };

        canvas->Bind(wxEVT_LEFT_DOWN, [this, i](wxMouseEvent& evt) {
            SetActivePlot(i);
            evt.Skip();
        });
    }

    LayoutGrid();

    // Rebuild control panel tabs to match grid
    m_controlPanel->RebuildTabs(m_gridRows, m_gridCols);

    // Auto-assign columns and choose normalization per axis
    const auto& ds = m_dataManager.dataset();
    if (ds.numCols > 0) {
        for (int i = 0; i < numPlots; i++) {
            size_t col1 = (i * 2) % ds.numCols;
            size_t col2 = (i * 2 + 1) % ds.numCols;
            m_plotConfigs[i] = {col1, col2};
            m_plotConfigs[i].xNorm = DefaultNormForColumn(col1);
            m_plotConfigs[i].yNorm = DefaultNormForColumn(col2);
        }
    }

    // Sync each tab's widgets with its config
    for (int i = 0; i < numPlots; i++)
        m_controlPanel->SetPlotConfig(i, m_plotConfigs[i]);

    SetActivePlot(0);

    if (ds.numRows > 0)
        UpdateAllPlots();
}

void MainFrame::SetActivePlot(int plotIndex) {
    if (plotIndex < 0 || plotIndex >= (int)m_canvases.size())
        return;

    bool alreadyActive = (m_activePlot == plotIndex);
    if (alreadyActive) return;

    m_activePlot = plotIndex;

    // Highlight label/tick area of active plot (not the canvas itself)
    wxColour activeBg(50, 50, 70);
    wxColour normalBg(30, 30, 40);
    for (int i = 0; i < (int)m_plotWidgets.size(); i++) {
        auto& pw = m_plotWidgets[i];
        wxColour bg = (i == plotIndex) ? activeBg : normalBg;
        if (pw.cellPanel) pw.cellPanel->SetBackgroundColour(bg);
        if (pw.xTickPanel) pw.xTickPanel->SetBackgroundColour(bg);
        if (pw.yTickPanel) pw.yTickPanel->SetBackgroundColour(bg);
        if (pw.topMargin) pw.topMargin->SetBackgroundColour(bg);
        if (pw.rightMargin) pw.rightMargin->SetBackgroundColour(bg);
        if (pw.xLabel) pw.xLabel->SetBackgroundColour(bg);
        if (pw.yLabel) pw.yLabel->SetBackgroundColour(bg);
        // Update tick label backgrounds
        for (auto* t : pw.xTicks) if (t) t->SetBackgroundColour(bg);
        for (auto* t : pw.yTicks) if (t) t->SetBackgroundColour(bg);
        if (pw.cellPanel) pw.cellPanel->Refresh();
    }

    // Canvas background stays black (no SetActive highlight)
    for (auto* c : m_canvases) c->SetActive(false);

    m_controlPanel->SelectTab(plotIndex);
    if (plotIndex < (int)m_plotConfigs.size())
        m_controlPanel->SetPlotConfig(plotIndex, m_plotConfigs[plotIndex]);
}

void MainFrame::HighlightAllPlots() {
    m_activePlot = -1;  // invalidate so next SetActivePlot always syncs
    wxColour activeBg(50, 50, 70);
    for (auto& pw : m_plotWidgets) {
        if (pw.cellPanel) pw.cellPanel->SetBackgroundColour(activeBg);
        if (pw.xTickPanel) pw.xTickPanel->SetBackgroundColour(activeBg);
        if (pw.yTickPanel) pw.yTickPanel->SetBackgroundColour(activeBg);
        if (pw.topMargin) pw.topMargin->SetBackgroundColour(activeBg);
        if (pw.rightMargin) pw.rightMargin->SetBackgroundColour(activeBg);
        if (pw.xLabel) pw.xLabel->SetBackgroundColour(activeBg);
        if (pw.yLabel) pw.yLabel->SetBackgroundColour(activeBg);
        for (auto* t : pw.xTicks) if (t) t->SetBackgroundColour(activeBg);
        for (auto* t : pw.yTicks) if (t) t->SetBackgroundColour(activeBg);
        if (pw.cellPanel) pw.cellPanel->Refresh();
    }
    for (auto* c : m_canvases) c->SetActive(false);
}

const std::vector<float>& MainFrame::GetNormalized(size_t col, NormMode mode) {
    NormCacheKey key{col, mode};
    auto it = m_normCache.find(key);
    if (it != m_normCache.end())
        return it->second;
    const auto& ds = m_dataManager.dataset();
    auto& cached = m_normCache[key];
    cached = NormalizeColumn(&ds.data[col], ds.numRows, ds.numCols, mode);
    return cached;
}

void MainFrame::InvalidateNormCache() {
    m_normCache.clear();
}

void MainFrame::UpdatePlot(int plotIndex) {
    const auto& ds = m_dataManager.dataset();
    if (ds.numRows == 0 || plotIndex < 0 || plotIndex >= (int)m_canvases.size())
        return;

    auto& cfg = m_plotConfigs[plotIndex];
    if (cfg.xCol >= ds.numCols) cfg.xCol = 0;
    if (cfg.yCol >= ds.numCols) cfg.yCol = 0;

    // Normalize each axis using cache
    const auto& xVals = GetNormalized(cfg.xCol, cfg.xNorm);
    const auto& yVals = GetNormalized(cfg.yCol, cfg.yNorm);

    // Z-axis normalization (optional)
    bool hasZ = (cfg.zCol >= 0 && static_cast<size_t>(cfg.zCol) < ds.numCols);
    const std::vector<float>* zValsPtr = nullptr;
    if (hasZ) {
        zValsPtr = &GetNormalized(static_cast<size_t>(cfg.zCol), cfg.zNorm);
    }

    float opacity = m_plotConfigs[plotIndex].opacity;

    // Subsample if dataset is very large to avoid GPU memory issues
    constexpr size_t MAX_DISPLAY_POINTS = 4000000;  // 4M points max per plot
    std::vector<size_t> displayIndices;
    bool subsampled = false;
    if (ds.numRows > MAX_DISPLAY_POINTS) {
        subsampled = true;

        // Guarantee the top/bottom EXTREME_K points in each plotted dimension
        // are included so outliers aren't lost to random subsampling.
        constexpr size_t EXTREME_K = 10;
        std::vector<size_t> mustInclude;
        auto findExtremes = [&](const std::vector<float>& vals) {
            using P = std::pair<float, size_t>;
            std::priority_queue<P> bottomK;  // max-heap: tracks smallest values
            std::priority_queue<P, std::vector<P>, std::greater<P>> topK;  // min-heap: tracks largest
            for (size_t i = 0; i < vals.size(); i++) {
                if (bottomK.size() < EXTREME_K || vals[i] < bottomK.top().first) {
                    bottomK.push({vals[i], i});
                    if (bottomK.size() > EXTREME_K) bottomK.pop();
                }
                if (topK.size() < EXTREME_K || vals[i] > topK.top().first) {
                    topK.push({vals[i], i});
                    if (topK.size() > EXTREME_K) topK.pop();
                }
            }
            while (!bottomK.empty()) { mustInclude.push_back(bottomK.top().second); bottomK.pop(); }
            while (!topK.empty()) { mustInclude.push_back(topK.top().second); topK.pop(); }
        };
        findExtremes(xVals);
        findExtremes(yVals);
        if (hasZ) findExtremes(*zValsPtr);

        // Deduplicate
        std::sort(mustInclude.begin(), mustInclude.end());
        mustInclude.erase(std::unique(mustInclude.begin(), mustInclude.end()), mustInclude.end());
        std::unordered_set<size_t> mustSet(mustInclude.begin(), mustInclude.end());

        // Reservoir sampling for remaining budget (avoids allocating a full N-element array)
        size_t budget = MAX_DISPLAY_POINTS - mustInclude.size();
        std::mt19937 rng(plotIndex * 42 + 7);  // deterministic per-plot seed
        std::vector<size_t> reservoir;
        reservoir.reserve(budget);
        size_t seen = 0;
        for (size_t i = 0; i < ds.numRows; i++) {
            if (mustSet.count(i)) continue;
            if (reservoir.size() < budget) {
                reservoir.push_back(i);
            } else {
                std::uniform_int_distribution<size_t> dist(0, seen);
                size_t j = dist(rng);
                if (j < budget) reservoir[j] = i;
            }
            seen++;
        }

        displayIndices = std::move(mustInclude);
        displayIndices.insert(displayIndices.end(), reservoir.begin(), reservoir.end());
        std::sort(displayIndices.begin(), displayIndices.end());
    }

    size_t numDisplay = subsampled ? displayIndices.size() : ds.numRows;
    std::vector<PointVertex> points;
    points.reserve(numDisplay);

    // Compute colormap values if a non-default colormap is active
    std::vector<float> colormapValues;
    if (m_colorMap != ColorMapType::Default) {
        colormapValues.resize(ds.numRows);

        if (m_colorVariable == 0) {
            // Color by density: build 2D density grid
            constexpr int GRID_SIZE = 128;
            std::vector<int> grid(GRID_SIZE * GRID_SIZE, 0);
            float dataMinX = -0.9f, dataMaxX = 0.9f;
            float dataMinY = -0.9f, dataMaxY = 0.9f;
            float gridW = (dataMaxX - dataMinX) / GRID_SIZE;
            float gridH = (dataMaxY - dataMinY) / GRID_SIZE;

            for (size_t r = 0; r < ds.numRows; r++) {
                int gx = static_cast<int>((xVals[r] - dataMinX) / gridW);
                int gy = static_cast<int>((yVals[r] - dataMinY) / gridH);
                gx = std::max(0, std::min(gx, GRID_SIZE - 1));
                gy = std::max(0, std::min(gy, GRID_SIZE - 1));
                grid[gy * GRID_SIZE + gx]++;
            }

            int maxDensity = *std::max_element(grid.begin(), grid.end());
            if (maxDensity == 0) maxDensity = 1;

            for (size_t r = 0; r < ds.numRows; r++) {
                int gx = static_cast<int>((xVals[r] - dataMinX) / gridW);
                int gy = static_cast<int>((yVals[r] - dataMinY) / gridH);
                gx = std::max(0, std::min(gx, GRID_SIZE - 1));
                gy = std::max(0, std::min(gy, GRID_SIZE - 1));
                float d = static_cast<float>(grid[gy * GRID_SIZE + gx]);
                colormapValues[r] = std::log(1.0f + d) / std::log(1.0f + maxDensity);
            }
        } else {
            // Color by a specific column variable
            size_t colorCol = static_cast<size_t>(m_colorVariable - 1);
            if (colorCol < ds.numCols) {
                float cMin, cMax;
                ds.columnRange(colorCol, cMin, cMax);
                float cRange = cMax - cMin;
                if (cRange == 0.0f) cRange = 1.0f;
                for (size_t r = 0; r < ds.numRows; r++)
                    colormapValues[r] = (ds.value(r, colorCol) - cMin) / cRange;
            }
        }
    }

    for (size_t di = 0; di < numDisplay; di++) {
        size_t r = subsampled ? displayIndices[di] : di;
        PointVertex v{};
        v.x = xVals[r];
        v.y = yVals[r];
        v.z = hasZ ? (*zValsPtr)[r] : 0.0f;
        if (m_colorMap != ColorMapType::Default && r < colormapValues.size()) {
            ColorMapLookup(m_colorMap, colormapValues[r], v.r, v.g, v.b, m_colorMapReversed);
        } else {
            v.r = 0.15f; v.g = 0.4f; v.b = 1.0f;
        }
        v.a = opacity;
        v.symbol = 0.0f;
        v.sizeScale = 1.0f;
        points.push_back(v);
    }

    // Pass display indices for subsampled datasets
    if (subsampled) {
        m_canvases[plotIndex]->SetDisplayIndices(displayIndices);
    } else {
        m_canvases[plotIndex]->SetDisplayIndices({});  // clear
    }
    m_canvases[plotIndex]->SetPoints(std::move(points));

    // Set axis labels (annotate with transform when applicable)
    if (plotIndex < (int)m_plotWidgets.size()) {
        auto formatLabel = [&](size_t col, NormMode norm) -> std::string {
            const std::string& name = ds.columnLabels[col];
            switch (norm) {
                case NormMode::Log10: {
                    float mn, mx;
                    ds.columnRange(col, mn, mx);
                    if (mn <= 0.0f)
                        return "log10(" + name + " - min(" + name + "))";
                    return "log10(" + name + ")";
                }
                case NormMode::Rank:
                    return "rank(" + name + ")";
                case NormMode::Gaussianize:
                    return "gaussian(" + name + ")";
                default:
                    return name;
            }
        };
        m_plotWidgets[plotIndex].xLabel->SetLabel(formatLabel(cfg.xCol, cfg.xNorm));
        m_plotWidgets[plotIndex].yLabel->SetLabel(formatLabel(cfg.yCol, cfg.yNorm));
    }

    // Re-apply current selection
    if (!m_selection.empty())
        m_canvases[plotIndex]->SetSelection(m_selection);
}

void MainFrame::UpdateAllPlots() {
    // Pre-normalize all needed columns before building plots.
    // This populates the cache so UpdatePlot doesn't do strided reads
    // interleaved with vertex construction.
    for (int i = 0; i < (int)m_canvases.size(); i++) {
        auto& cfg = m_plotConfigs[i];
        const auto& ds = m_dataManager.dataset();
        if (ds.numRows == 0) continue;
        size_t xc = std::min(cfg.xCol, ds.numCols - 1);
        size_t yc = std::min(cfg.yCol, ds.numCols - 1);
        GetNormalized(xc, cfg.xNorm);
        GetNormalized(yc, cfg.yNorm);
        if (cfg.zCol >= 0 && static_cast<size_t>(cfg.zCol) < ds.numCols)
            GetNormalized(static_cast<size_t>(cfg.zCol), cfg.zNorm);
    }

    for (int i = 0; i < (int)m_canvases.size(); i++)
        UpdatePlot(i);
}

void MainFrame::HandleBrushRect(int plotIndex, float x0, float y0, float x1, float y1, int brushMode) {
    const auto& ds = m_dataManager.dataset();
    if (ds.numRows == 0)
        return;

    // The brush rect is in the normalized coordinate space of the brushing plot.
    // Use cached normalization to avoid recomputing on every drag event.
    auto& cfg = m_plotConfigs[plotIndex];

    const auto& xVals = GetNormalized(cfg.xCol, cfg.xNorm);
    const auto& yVals = GetNormalized(cfg.yCol, cfg.yNorm);

    bool hasZ = (cfg.zCol >= 0 && (size_t)cfg.zCol < ds.numCols);
    const std::vector<float>* zVals = nullptr;
    if (hasZ)
        zVals = &GetNormalized((size_t)cfg.zCol, cfg.zNorm);

    const float* m = cfg.rotMatrix;

    float rectMinX = std::min(x0, x1);
    float rectMaxX = std::max(x0, x1);
    float rectMinY = std::min(y0, y1);
    float rectMaxY = std::max(y0, y1);

    if (m_selection.size() != ds.numRows)
        m_selection.assign(ds.numRows, 0);

    if (brushMode == 0) {
        // Replace: clear only the current brush's selections, preserve other brushes
        for (auto& s : m_selection)
            if (s == m_activeBrush) s = 0;
    }

int matchCount = 0;
    for (size_t r = 0; r < ds.numRows; r++) {
        float ox = xVals[r];
        float oy = yVals[r];
        float oz = zVals ? (*zVals)[r] : 0.0f;
        float px = m[0]*ox + m[1]*oy + m[2]*oz;
        float py = m[3]*ox + m[4]*oy + m[5]*oz;
        if (px >= rectMinX && px <= rectMaxX &&
            py >= rectMinY && py <= rectMaxY) {
            if (brushMode == 2) {
                 // Remove: deselect points matching the active brush
                if (m_selection[r] == m_activeBrush)
                    m_selection[r] = 0;
             } else {
                m_selection[r] = m_activeBrush;
             }
            matchCount++;
         }
     }
    PropagateSelection(m_selection);

       // Log the brush operation.  Throttled per plot so a drag (many calls)
       // collapses to one final-value line, while discrete ops (arrow-step,
       // click) still get logged.  Mode: 0=select, 1=extend, 2=erase.
    int selCount = 0;
    for (int s : m_selection) if (s > 0) selCount++;
    auto fmtRange = [&](float lo, float hi, size_t col) -> wxString {
        float mn, mx;
        ds.columnRange(col, mn, mx);
        float loD = mn + ((std::min(lo, hi) + 0.9f) / 1.8f) * (mx - mn);
        float hiD = mn + ((std::max(lo, hi) + 0.9f) / 1.8f) * (mx - mn);
        return LogAxisRange(loD, hiD, col);
       };
    wxString xRange = fmtRange(rectMinX, rectMaxX, cfg.xCol);
    wxString yRange = fmtRange(rectMinY, rectMaxY, cfg.yCol);
    const char* op = (brushMode == 1 ? "Extend" : brushMode == 2 ? "Erase" : "Select");
    LogActionThrottled(wxString::Format("brush_%d", plotIndex),
        wxString::Format("%s on %s: X [%s] Y [%s], brush %d, %d / %zu selected",
            wxString(op), PlotLoc(plotIndex), xRange, yRange,
            m_activeBrush, selCount, m_selection.size()));
}

void MainFrame::PropagateSelection(const std::vector<int>& selection) {
    m_selection = selection;
    // Update the active plot immediately and defer the rest to the
    // next event loop iteration so it gets a full frame to itself.
    if (m_activePlot >= 0 && m_activePlot < (int)m_canvases.size()) {
        m_canvases[m_activePlot]->SetSelection(m_selection);
        m_canvases[m_activePlot]->Update();
    }
    CallAfter([this, selection]() {
        for (int i = 0; i < (int)m_canvases.size(); i++)
            if (i != m_activePlot)
                m_canvases[i]->SetSelection(selection);
    });

    int count = 0;
    for (int s : m_selection) if (s > 0) count++;
    m_controlPanel->SetSelectionInfo(count, static_cast<int>(m_selection.size()));
    float pct = m_selection.size() > 0 ? (100.0f * count / m_selection.size()) : 0;
    SetStatusText(m_dataStatusText + wxString::Format("  |  Selected: %d / %zu (%.1f%%)", count, m_selection.size(), pct));
}

void MainFrame::ClearAllSelections() {
    m_selection.assign(m_selection.size(), 0);
    PropagateSelection(m_selection);
    LogAction("Cleared selection");
}

void MainFrame::InvertAllSelections() {
    for (auto& s : m_selection)
        s = (s == 0) ? m_activeBrush : 0;
    PropagateSelection(m_selection);
    LogAction("Inverted selection");
}

NormMode MainFrame::DefaultNormForColumn(size_t col) const {
    const auto& ds = m_dataManager.dataset();
    if (col >= ds.numCols) return NormMode::Trim1e3;
    float lo = 0, hi = 0;
    size_t nPos = 0, nNeg = 0, nFinite = 0;
    for (size_t r = 0; r < ds.numRows; r++) {
        float v = ds.value(r, col);
        if (!std::isfinite(v)) continue;
        nFinite++;
        if (v < lo) lo = v;
        if (v > hi) hi = v;
        if (v > 0) nPos++;
        if (v < 0) nNeg++;
    }
    // Use MaxAbs only if data is genuinely bipolar:
    // - range ratio: the smaller side is at least 10% of the larger
    // - count ratio: at least 5% of values are on the minority side
    if (lo < 0 && hi > 0 && nFinite > 0) {
        float rangeRatio = std::min(-lo, hi) / std::max(-lo, hi);
        float countRatio = static_cast<float>(std::min(nPos, nNeg)) / nFinite;
        if (rangeRatio > 0.1f && countRatio > 0.05f) return NormMode::MaxAbs;
    }
    return NormMode::Trim1e3;
}

void MainFrame::KillSelectedPoints() {
    int count = 0;
    for (int s : m_selection) if (s > 0) count++;
    if (count == 0) return;

    size_t removed = m_dataManager.removeSelectedRows(m_selection);
    if (removed == 0) return;

    InvalidateNormCache();
    // Reset selection and rebuild all plots with reduced data
    const auto& ds = m_dataManager.dataset();
    m_selection.assign(ds.numRows, 0);
    UpdateAllPlots();
    PropagateSelection(m_selection);

    m_dataStatusText = wxString::Format("%zu rows x %zu columns", ds.numRows, ds.numCols);
    SetStatusText(m_dataStatusText + wxString::Format("  |  Deleted %zu points, %zu remaining",
                                    removed, ds.numRows));
    LogAction(wxString::Format("Killed %zu selected point(s)", removed));
}

void MainFrame::LoadFile(const std::string& path) {
    wxProgressDialog progressDlg("Loading Data", "Loading " + wxString(path).AfterLast('/'),
                                  100, this,
                                  wxPD_APP_MODAL | wxPD_AUTO_HIDE | wxPD_SMOOTH | wxPD_CAN_ABORT);

    bool cancelled = false;
    auto progressCb = [&](size_t current, size_t total) -> bool {
        int pct = (total > 0) ? static_cast<int>((current * 100) / total) : 0;
        pct = std::min(pct, 99);
        wxString msg;
        if (total > 10000) {
            msg = wxString::Format("Loading... %zu KB / %zu KB", current / 1024, total / 1024);
        } else {
            msg = wxString::Format("Loading... %zu / %zu", current, total);
        }
        cancelled = !progressDlg.Update(pct, msg);
        wxYield();
        return !cancelled;
    };

    if (!m_dataManager.loadFile(path, progressCb, m_maxRows)) {
        if (!cancelled) {
            wxMessageBox("Failed to load file:\n" + m_dataManager.errorMessage(),
                         "Load Error", wxOK | wxICON_ERROR, this);
        }
        return;
    }
    const auto& ds = m_dataManager.dataset();

    InvalidateNormCache();
    m_controlPanel->SetColumns(ds.columnLabels);
    m_dataStatusText = wxString::Format("%zu rows x %zu columns", ds.numRows, ds.numCols);
    m_selection.assign(ds.numRows, 0);
    SetStatusText(m_dataStatusText + wxString::Format("  |  Selected: 0 / %zu (0.0%%)", ds.numRows));

    // Auto-assign column pairs to plots
    int numPlots = m_gridRows * m_gridCols;
    for (int i = 0; i < numPlots; i++) {
        size_t col1 = (i * 2) % ds.numCols;
        size_t col2 = (i * 2 + 1) % ds.numCols;
        m_plotConfigs[i] = {col1, col2};
        m_plotConfigs[i].xNorm = DefaultNormForColumn(col1);
        m_plotConfigs[i].yNorm = DefaultNormForColumn(col2);
    }
    // Set each plot's Z-axis to the next plot's X-axis
    for (int i = 0; i < numPlots; i++) {
        int next = (i + 1) % numPlots;
        m_plotConfigs[i].zCol = static_cast<int>(m_plotConfigs[next].xCol);
        m_plotConfigs[i].zNorm = DefaultNormForColumn(m_plotConfigs[next].xCol);
    }

    // Set default point size and opacity based on dataset size
    float defaultSize = std::max(0.5f, std::min(30.0f,
        14.0f - 2.0f * std::log10(static_cast<float>(ds.numRows))));
    defaultSize = std::round(defaultSize * 10.0f) / 10.0f;
    float defaultOpacity = std::max(0.03f, std::min(1.0f,
        1.2f - 0.2f * std::log10(static_cast<float>(ds.numRows))));
    defaultOpacity = std::round(defaultOpacity * 100.0f) / 100.0f;
    for (auto& cfg : m_plotConfigs) {
        cfg.pointSize = defaultSize;
        cfg.opacity = defaultOpacity;
    }
    for (auto* c : m_canvases) {
        c->SetPointSize(defaultSize);
        c->SetOpacity(defaultOpacity);
    }
    m_controlPanel->SetGlobalPointSize(defaultSize);

    SetTitle("Viewpoints — " + wxString(path).AfterLast('/'));

    // Sync each tab's widgets with its config
    for (int i = 0; i < numPlots; i++)
        m_controlPanel->SetPlotConfig(i, m_plotConfigs[i]);

    UpdateAllPlots();

    SetActivePlot(0);

    LogAction(wxString::Format("Loaded '%s': %zu rows x %zu columns",
        wxString(path).AfterLast('/'), ds.numRows, ds.numCols));
}

void MainFrame::OnOpen(wxCommandEvent& event) {
    // Hide canvases so the file dialog isn't covered by Metal layers
    for (auto* c : m_canvases) c->Hide();

    wxFileDialog dialog(this, "Open Data File", "", "",
        "All supported files|*.txt;*.csv;*.dat;*.tsv;*.parquet;*.pq|"
        "Parquet files (*.parquet)|*.parquet;*.pq|"
        "Text files (*.txt)|*.txt|"
        "CSV files (*.csv)|*.csv|"
        "All files (*.*)|*.*",
        wxFD_OPEN | wxFD_FILE_MUST_EXIST);

    int result = dialog.ShowModal();
    for (auto* c : m_canvases) c->Show();
    Layout();

    if (result == wxID_OK)
        LoadFile(dialog.GetPath().ToStdString());
}

void MainFrame::OnSave(bool selectedOnly) {
    const auto& ds = m_dataManager.dataset();
    if (ds.numRows == 0) {
        wxMessageBox("No data to save.", "Save", wxOK | wxICON_INFORMATION, this);
        return;
    }

    if (selectedOnly) {
        int count = 0;
        for (int s : m_selection) if (s > 0) count++;
        if (count == 0) {
            wxMessageBox("No points selected.", "Save Selected", wxOK | wxICON_INFORMATION, this);
            return;
        }
    }

    wxString defaultName = selectedOnly ? "selected.parquet" : "data.parquet";
    wxFileDialog dialog(this,
        selectedOnly ? "Save Selected Points" : "Save All Data",
        "", defaultName,
        "Parquet files (*.parquet)|*.parquet|CSV files (*.csv)|*.csv|Text files (*.txt)|*.txt|All files (*.*)|*.*",
        wxFD_SAVE | wxFD_OVERWRITE_PROMPT);

    if (dialog.ShowModal() == wxID_OK) {
        std::string path = dialog.GetPath().ToStdString();
        const auto& sel = selectedOnly ? m_selection : std::vector<int>{};

        bool ok;
        // Choose format based on file extension
        if (path.size() >= 8 && path.substr(path.size() - 8) == ".parquet") {
            ok = m_dataManager.saveAsParquet(path, sel);
        } else {
            ok = m_dataManager.saveAsCsv(path, sel);
        }

        if (ok) {
            SetStatusText(m_dataStatusText + "  |  Saved: " + dialog.GetPath());
            LogAction(wxString::Format("%s to '%s'",
                     selectedOnly ? "Saved selected" : "Saved all",
                     dialog.GetPath().AfterLast('/')));
         } else {
            wxMessageBox("Failed to save file.", "Save Error", wxOK | wxICON_ERROR, this);
         }
    }
}

void MainFrame::LoadFileFromPath(const std::string& path) {
    CallAfter([this, path]() { LoadFile(path); });
}

MainFrame::~MainFrame() {
    m_stdinRunning = false;
    if (m_stdinThread.joinable())
        m_stdinThread.join();
}

void MainFrame::StartStdinReader(const std::string& header) {
    m_stdinHeader = header;
    m_stdinRunning = true;
    m_stdinFirstSnapshot = true;

    SetTitle("Viewpoints — stdin (streaming)");
    SetStatusText("Waiting for first data snapshot from stdin...");

    m_stdinThread = std::thread([this]() {
        std::string line;
        std::vector<std::string> currentSnapshot;
        size_t snapshotBytes = 0;
        bool overflow = false;

        while (m_stdinRunning && std::getline(std::cin, line)) {
            // Strip trailing \r
            if (!line.empty() && line.back() == '\r')
                line.pop_back();

            if (line == "---") {
                if (overflow) {
                    fprintf(stderr, "stdin snapshot exceeded limits; skipped\n");
                    currentSnapshot.clear();
                    snapshotBytes = 0;
                    overflow = false;
                } else if (!currentSnapshot.empty()) {
                    {
                        std::lock_guard<std::mutex> lock(m_stdinMutex);
                        m_stdinSnapshot = std::move(currentSnapshot);
                    }
                    currentSnapshot.clear();
                    snapshotBytes = 0;

                    auto* evt = new wxCommandEvent(wxEVT_COMMAND_MENU_SELECTED, ID_StdinSnapshot);
                    wxQueueEvent(this, evt);
                }
            } else if (!line.empty()) {
                if (overflow)
                    continue;
                if (line.size() > kMaxAsciiLineBytes ||
                    currentSnapshot.size() >= kMaxStdinSnapshotLines ||
                    snapshotBytes + line.size() > kMaxStdinSnapshotBytes) {
                    overflow = true;
                    currentSnapshot.clear();
                    snapshotBytes = 0;
                    continue;
                }
                snapshotBytes += line.size();
                currentSnapshot.push_back(line);
            }
        }
        m_stdinRunning = false;
    });
}

void MainFrame::OnStdinSnapshot(wxCommandEvent& event) {
    std::vector<std::string> snapshot;
    {
        std::lock_guard<std::mutex> lock(m_stdinMutex);
        snapshot = std::move(m_stdinSnapshot);
    }

    if (snapshot.empty())
        return;

    // Prepend the header line
    snapshot.insert(snapshot.begin(), m_stdinHeader);

    if (!m_dataManager.replaceFromLines(snapshot)) {
        fprintf(stderr, "stdin snapshot parse failed: %s\n", m_dataManager.errorMessage().c_str());
        return;
    }

    const auto& ds = m_dataManager.dataset();
    InvalidateNormCache();

    if (m_stdinFirstSnapshot) {
        m_stdinFirstSnapshot = false;
        m_controlPanel->SetColumns(ds.columnLabels);

        // Auto-assign column pairs to plots
        int numPlots = m_gridRows * m_gridCols;
        for (int i = 0; i < numPlots; i++) {
            size_t col1 = (i * 2) % ds.numCols;
            size_t col2 = (i * 2 + 1) % ds.numCols;
            m_plotConfigs[i] = {col1, col2};
            m_plotConfigs[i].xNorm = DefaultNormForColumn(col1);
            m_plotConfigs[i].yNorm = DefaultNormForColumn(col2);
        }
        for (int i = 0; i < numPlots; i++) {
            int next = (i + 1) % numPlots;
            m_plotConfigs[i].zCol = static_cast<int>(m_plotConfigs[next].xCol);
            m_plotConfigs[i].zNorm = DefaultNormForColumn(m_plotConfigs[next].xCol);
        }

        float defaultSize = std::max(0.5f, std::min(30.0f,
            14.0f - 2.0f * std::log10(static_cast<float>(ds.numRows))));
        defaultSize = std::round(defaultSize * 10.0f) / 10.0f;
        float defaultOpacity = std::max(0.03f, std::min(1.0f,
            1.2f - 0.2f * std::log10(static_cast<float>(ds.numRows))));
        defaultOpacity = std::round(defaultOpacity * 100.0f) / 100.0f;
        for (auto& cfg : m_plotConfigs) {
            cfg.pointSize = defaultSize;
            cfg.opacity = defaultOpacity;
        }
        for (auto* c : m_canvases) {
            c->SetPointSize(defaultSize);
            c->SetOpacity(defaultOpacity);
        }
        m_controlPanel->SetGlobalPointSize(defaultSize);

        for (int i = 0; i < numPlots; i++)
            m_controlPanel->SetPlotConfig(i, m_plotConfigs[i]);

        SetActivePlot(0);
    }

    // Preserve selections by PID (column 0) across snapshots
    if (m_stdinFirstSnapshot) {
        // Already set to false above, but just in case
        m_selection.assign(ds.numRows, 0);
    } else {
        // Build PID -> selection map from old selection
        // (m_selection still has old size, m_stdinPrevPIDs has old PIDs)
        std::unordered_map<int, int> pidSelection;
        for (size_t r = 0; r < m_stdinPrevPIDs.size() && r < m_selection.size(); r++) {
            if (m_selection[r] > 0)
                pidSelection[m_stdinPrevPIDs[r]] = m_selection[r];
        }

        // Rebuild selection for new rows by matching PIDs
        m_selection.assign(ds.numRows, 0);
        for (size_t r = 0; r < ds.numRows; r++) {
            int pid = static_cast<int>(ds.value(r, 0));
            auto it = pidSelection.find(pid);
            if (it != pidSelection.end())
                m_selection[r] = it->second;
        }
    }

    // Store current PIDs for next snapshot
    m_stdinPrevPIDs.resize(ds.numRows);
    for (size_t r = 0; r < ds.numRows; r++)
        m_stdinPrevPIDs[r] = static_cast<int>(ds.value(r, 0));

    m_dataStatusText = wxString::Format("%zu rows x %zu columns (streaming)", ds.numRows, ds.numCols);
    int selCount = 0;
    for (int s : m_selection) if (s > 0) selCount++;
    float pct = ds.numRows > 0 ? (100.0f * selCount / ds.numRows) : 0;
    SetStatusText(m_dataStatusText + wxString::Format("  |  Selected: %d / %zu (%.1f%%)", selCount, ds.numRows, pct));
    UpdateAllPlots();
      // Throttled: streaming snapshots can arrive faster than the log flush
      // interval, so coalesce to one per-frame-sized line carrying the latest count.
    LogActionThrottled("stdin",
        wxString::Format("Loaded %zu rows x %zu columns (streaming)", ds.numRows, ds.numCols));
}

void MainFrame::OnQuit(wxCommandEvent& event) { Close(true); }

void MainFrame::OnAbout(wxCommandEvent& event) {
    wxMessageBox(
        "Viewpoints\n\n"
        "Fast interactive linked plotting\n"
        "of large multivariate datasets\n\n"
        "Original authors: Creon Levit & Paul Gazis\n"
        "Modernized with wxWidgets + WebGPU",
        "About Viewpoints", wxOK | wxICON_INFORMATION, this);
}

void MainFrame::OnAddRow(wxCommandEvent& event) {
    m_gridRows++;
    RebuildGrid();
    LogAction(wxString::Format("Grid resized to %d x %d", m_gridRows, m_gridCols));
}

void MainFrame::OnAddCol(wxCommandEvent& event) {
    m_gridCols++;
    RebuildGrid();
    LogAction(wxString::Format("Grid resized to %d x %d", m_gridRows, m_gridCols));
}

void MainFrame::OnRemoveRow(wxCommandEvent& event) {
    if (m_gridRows > 1) {
        m_gridRows--;
        RebuildGrid();
        LogAction(wxString::Format("Grid resized to %d x %d", m_gridRows, m_gridCols));
      }
}

void MainFrame::OnRemoveCol(wxCommandEvent& event) {
    if (m_gridCols > 1) {
        m_gridCols--;
        RebuildGrid();
        LogAction(wxString::Format("Grid resized to %d x %d", m_gridRows, m_gridCols));
      }
}

wxString MainFrame::BuildTooltipText(int dataRow) {
    const auto& ds = m_dataManager.dataset();
    if (dataRow < 0 || dataRow >= (int)ds.numRows) return "";

    wxString text;
    for (size_t c = 0; c < ds.numCols; c++) {
        float val = ds.value(dataRow, c);
        wxString valStr;
        if (c < ds.columnMeta.size() && ds.columnMeta[c].isCategorical) {
            const auto& cats = ds.columnMeta[c].categories;
            if (!cats.empty()) {
                int idx = std::max(0, std::min(static_cast<int>(std::round(val)),
                                               static_cast<int>(cats.size()) - 1));
                valStr = wxString::FromUTF8(cats[idx]);
            } else {
                valStr = wxString::Format("%.6g", val);
            }
        } else {
            valStr = wxString::Format("%.6g", val);
        }
        if (c > 0) text += "\n";
        text += wxString::Format("%s: %s", ds.columnLabels[c], valStr);
    }
    return text;
}

void MainFrame::HideAllTooltips() {
    for (auto* tt : m_tooltips) {
        if (tt->IsShown()) tt->Hide();
    }
}

void MainFrame::LayoutGrid() {
    wxSize sz = m_gridPanel->GetClientSize();
    int totalW = sz.GetWidth();
    int totalH = sz.GetHeight();
    if (totalW < 1 || totalH < 1) return;

    int numPlots = m_gridRows * m_gridCols;
    if (numPlots == 0 || (int)m_plotWidgets.size() != numPlots) return;

    int gapW = GRID_GAP * (m_gridCols - 1);
    int gapH = GRID_GAP * (m_gridRows - 1);
    int availW = totalW - gapW;
    int availH = totalH - gapH;
    if (availW < m_gridCols || availH < m_gridRows) return;

    // Convert proportions to pixel widths
    std::vector<int> colPx(m_gridCols);
    int usedW = 0;
    for (int c = 0; c < m_gridCols; c++) {
        colPx[c] = static_cast<int>(m_colWidths[c] * availW);
        usedW += colPx[c];
    }
    colPx[m_gridCols - 1] += (availW - usedW); // distribute rounding remainder

    // Convert proportions to pixel heights
    std::vector<int> rowPx(m_gridRows);
    int usedH = 0;
    for (int r = 0; r < m_gridRows; r++) {
        rowPx[r] = static_cast<int>(m_rowHeights[r] * availH);
        usedH += rowPx[r];
    }
    rowPx[m_gridRows - 1] += (availH - usedH);

    // Position each cell panel
    int y = 0;
    for (int r = 0; r < m_gridRows; r++) {
        int x = 0;
        for (int c = 0; c < m_gridCols; c++) {
            int idx = r * m_gridCols + c;
            auto* cell = m_plotWidgets[idx].cellPanel;
            if (cell) {
                cell->SetSize(x, y, colPx[c], rowPx[r]);
                cell->Layout();
                PositionOverflowArrows(idx);
            }
            x += colPx[c] + GRID_GAP;
        }
        y += rowPx[r] + GRID_GAP;
    }
}

void MainFrame::PositionOverflowArrows(int pi) {
    if (pi < 0 || pi >= (int)m_plotWidgets.size() || pi >= (int)m_canvases.size())
        return;
    auto& pw2 = m_plotWidgets[pi];
    if (!pw2.cellPanel || !m_canvases[pi])
        return;

    bool left   = pw2.arrowLeft   && pw2.arrowLeft->IsShown();
    bool right  = pw2.arrowRight  && pw2.arrowRight->IsShown();
    bool top    = pw2.arrowTop    && pw2.arrowTop->IsShown();
    bool bottom = pw2.arrowBottom && pw2.arrowBottom->IsShown();
    if (!left && !right && !top && !bottom)
        return;

    // Raise visible arrows above tick panels and other siblings
    if (left)   pw2.arrowLeft->Raise();
    if (right)  pw2.arrowRight->Raise();
    if (top)    pw2.arrowTop->Raise();
    if (bottom) pw2.arrowBottom->Raise();

    // Compute canvas position relative to cellPanel (arrow parent)
    wxPoint canvasPos(0, 0);
    wxWindow* w = m_canvases[pi];
    while (w && w != pw2.cellPanel) {
        wxPoint pp = w->GetPosition();
        canvasPos.x += pp.x;
        canvasPos.y += pp.y;
        w = w->GetParent();
    }
    wxSize canvasSize = m_canvases[pi]->GetClientSize();

    int cx = canvasPos.x + canvasSize.GetWidth() / 2;
    int cy = canvasPos.y + canvasSize.GetHeight() / 2;

    if (left) {
        wxSize sz = pw2.arrowLeft->GetBestSize();
        pw2.arrowLeft->SetSize(sz);
        pw2.arrowLeft->SetPosition(wxPoint(canvasPos.x - sz.GetWidth() - 1,
                                           cy - sz.GetHeight() / 2));
    }
    if (right) {
        wxSize sz = pw2.arrowRight->GetBestSize();
        pw2.arrowRight->SetSize(sz);
        pw2.arrowRight->SetPosition(wxPoint(canvasPos.x + canvasSize.GetWidth() + 1,
                                            cy - sz.GetHeight() / 2));
    }
    if (top) {
        wxSize sz = pw2.arrowTop->GetBestSize();
        pw2.arrowTop->SetSize(sz);
        pw2.arrowTop->SetPosition(wxPoint(cx - sz.GetWidth() / 2,
                                          canvasPos.y - sz.GetHeight() - 1));
    }
    if (bottom) {
        wxSize sz = pw2.arrowBottom->GetBestSize();
        pw2.arrowBottom->SetSize(sz);
        pw2.arrowBottom->SetPosition(wxPoint(cx - sz.GetWidth() / 2,
                                             canvasPos.y + canvasSize.GetHeight() + 1));
    }
}

MainFrame::DividerHit MainFrame::HitTestDivider(int mx, int my, int& hitCol, int& hitRow) {
    wxSize sz = m_gridPanel->GetClientSize();
    int availW = sz.GetWidth() - GRID_GAP * (m_gridCols - 1);
    int availH = sz.GetHeight() - GRID_GAP * (m_gridRows - 1);

    hitCol = -1;
    hitRow = -1;

    // Compute the center of each column boundary gap
    std::vector<int> colCenters(m_gridCols - 1);
    int x = 0;
    for (int c = 0; c < m_gridCols - 1; c++) {
        x += static_cast<int>(m_colWidths[c] * availW);
        colCenters[c] = x + GRID_GAP / 2;
        x += GRID_GAP;
    }

    // Compute the center of each row boundary gap
    std::vector<int> rowCenters(m_gridRows - 1);
    int y = 0;
    for (int r = 0; r < m_gridRows - 1; r++) {
        y += static_cast<int>(m_rowHeights[r] * availH);
        rowCenters[r] = y + GRID_GAP / 2;
        y += GRID_GAP;
    }

    // First pass: check for intersection hits with large grab radius
    int half = CORNER_GRAB / 2;
    for (int c = 0; c < (int)colCenters.size(); c++) {
        if (std::abs(mx - colCenters[c]) <= half) {
            for (int r = 0; r < (int)rowCenters.size(); r++) {
                if (std::abs(my - rowCenters[r]) <= half) {
                    hitCol = c;
                    hitRow = r;
                    return DividerHit::Intersection;
                }
            }
        }
    }

    // Second pass: narrow edge detection using GRID_GAP
    for (int c = 0; c < (int)colCenters.size(); c++) {
        int gapLeft = colCenters[c] - GRID_GAP / 2;
        if (mx >= gapLeft && mx < gapLeft + GRID_GAP) {
            hitCol = c;
            return DividerHit::Vertical;
        }
    }

    for (int r = 0; r < (int)rowCenters.size(); r++) {
        int gapTop = rowCenters[r] - GRID_GAP / 2;
        if (my >= gapTop && my < gapTop + GRID_GAP) {
            hitRow = r;
            return DividerHit::Horizontal;
        }
    }

    return DividerHit::None;
}

void MainFrame::OnGridSize(wxSizeEvent& event) {
    LayoutGrid();
    if (m_logSizer && m_logSizer->IsShown(m_logPanel))
        m_logPanel->Refresh();
    event.Skip();
}

void MainFrame::OnGridMouse(wxMouseEvent& event) {
    int mx = event.GetX();
    int my = event.GetY();

    if (event.LeftDown()) {
        int col, row;
        DividerHit hit = HitTestDivider(mx, my, col, row);
        if (hit != DividerHit::None) {
            m_dividerHit = hit;
            m_dragCol = col;
            m_dragRow = row;
            m_draggingDivider = true;
            m_dragStart = wxPoint(mx, my);
            if (col >= 0) {
                m_dragStartColWidth0 = m_colWidths[col];
                m_dragStartColWidth1 = m_colWidths[col + 1];
            }
            if (row >= 0) {
                m_dragStartRowHeight0 = m_rowHeights[row];
                m_dragStartRowHeight1 = m_rowHeights[row + 1];
            }
            m_gridPanel->CaptureMouse();
        }
    } else if (event.Dragging() && m_draggingDivider) {
        wxSize sz = m_gridPanel->GetClientSize();
        int availW = sz.GetWidth() - GRID_GAP * (m_gridCols - 1);
        int availH = sz.GetHeight() - GRID_GAP * (m_gridRows - 1);

        if (m_dragCol >= 0 && availW > 0) {
            double dx = static_cast<double>(mx - m_dragStart.x) / availW;
            double newW0 = m_dragStartColWidth0 + dx;
            double newW1 = m_dragStartColWidth1 - dx;
            double minFrac = static_cast<double>(MIN_CELL_W) / availW;
            if (newW0 < minFrac) { newW0 = minFrac; newW1 = m_dragStartColWidth0 + m_dragStartColWidth1 - minFrac; }
            if (newW1 < minFrac) { newW1 = minFrac; newW0 = m_dragStartColWidth0 + m_dragStartColWidth1 - minFrac; }
            m_colWidths[m_dragCol] = newW0;
            m_colWidths[m_dragCol + 1] = newW1;
        }

        if (m_dragRow >= 0 && availH > 0) {
            double dy = static_cast<double>(my - m_dragStart.y) / availH;
            double newH0 = m_dragStartRowHeight0 + dy;
            double newH1 = m_dragStartRowHeight1 - dy;
            double minFrac = static_cast<double>(MIN_CELL_H) / availH;
            if (newH0 < minFrac) { newH0 = minFrac; newH1 = m_dragStartRowHeight0 + m_dragStartRowHeight1 - minFrac; }
            if (newH1 < minFrac) { newH1 = minFrac; newH0 = m_dragStartRowHeight0 + m_dragStartRowHeight1 - minFrac; }
            m_rowHeights[m_dragRow] = newH0;
            m_rowHeights[m_dragRow + 1] = newH1;
        }

        LayoutGrid();
        LogPlotSashIfVisible();
    } else if (event.LeftUp()) {
        if (m_draggingDivider) {
            m_gridPanel->ReleaseMouse();
            m_draggingDivider = false;
            m_dividerHit = DividerHit::None;
            m_dragCol = -1;
            m_dragRow = -1;
        }
    } else if (event.Moving()) {
        int col, row;
        DividerHit hit = HitTestDivider(mx, my, col, row);
        switch (hit) {
            case DividerHit::Vertical:
                m_gridPanel->SetCursor(wxCursor(wxCURSOR_SIZEWE));
                break;
            case DividerHit::Horizontal:
                m_gridPanel->SetCursor(wxCursor(wxCURSOR_SIZENS));
                break;
            case DividerHit::Intersection:
                m_gridPanel->SetCursor(wxCursor(wxCURSOR_SIZING));
                break;
        case DividerHit::None:
                m_gridPanel->SetCursor(wxNullCursor);
                break;
          }
      }
}

// ============================================================
//  Action logging (output-only, Phase 1)
// ============================================================

void MainFrame::SetupLogThrottle() {
    m_logThrottle = new LogThrottle();
    m_logThrottle->SetEmit([this](const wxString& /*key*/, const wxString& text) {
        LogAction(text);
    });
    m_logTimer.SetOwner(this);
    Bind(wxEVT_TIMER, &MainFrame::OnLogTick, this, m_logTimer.GetId());
    m_logTimer.Start(LOG_FLUSH_MS);
}

void MainFrame::OnLogTick(wxTimerEvent&) {
    if (m_logThrottle)
        m_logThrottle->Flush();
}

static void TrimEnds(std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) a++;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) b--;
    s = s.substr(a, b - a);
}

static bool ParseFullFloat(const std::string& s, float& v) {
    if (s.empty()) return false;
    char* end = nullptr;
    v = std::strtof(s.c_str(), &end);
    if (end == s.c_str()) return false;
    while (*end && std::isspace(static_cast<unsigned char>(*end))) end++;
    return *end == '\0';
}

// "lo, hi", or the older "lo - hi" still accepted from lines already in the log.
static void CollectRangeSplits(const std::string& s, const char* sep,
                               std::vector<std::pair<std::string, std::string>>& out) {
    const size_t n = std::strlen(sep);
    size_t start = 0;
    while (start < s.size()) {
        auto pos = s.find(sep, start);
        if (pos == std::string::npos) break;
        std::string lo = s.substr(0, pos);
        std::string hi = s.substr(pos + n);
        TrimEnds(lo);
        TrimEnds(hi);
        if (!lo.empty() && !hi.empty())
            out.emplace_back(std::move(lo), std::move(hi));
        start = pos + n;
    }
}

static int FindCategory(const DataSet& ds, size_t col, const std::string& name) {
    if (col >= ds.columnMeta.size()) return -1;
    wxString want = wxString::FromUTF8(name);
    const auto& cats = ds.columnMeta[col].categories;
    for (int i = 0; i < (int)cats.size(); ++i) {
        if (wxString::FromUTF8(cats[i]).CmpNoCase(want) == 0)
            return i;
    }
    return -1;
}

// Inverse of the brush-log mapping: data = mn + ((norm + 0.9) / 1.8) * span.
static float DataToNorm(float data, float mn, float mx) {
    float span = mx - mn;
    if (span == 0.0f) span = 1.0f;
    return (data - mn) / span * 1.8f - 0.9f;
}

static bool RangeToNorm(const DataSet& ds, size_t col, const std::string& text,
                        float& n0, float& n1) {
    if (col >= ds.numCols) return false;
    std::vector<std::pair<std::string, std::string>> splits;
    CollectRangeSplits(text, ", ", splits);
    CollectRangeSplits(text, ",", splits);
    CollectRangeSplits(text, " - ", splits);

    float d0 = 0.f, d1 = 0.f;
    bool found = false;
    bool cat = col < ds.columnMeta.size() && ds.columnMeta[col].isCategorical;
    for (const auto& [a, b] : splits) {
        if (cat) {
            int i0 = FindCategory(ds, col, a);
            int i1 = FindCategory(ds, col, b);
            if (i0 < 0 || i1 < 0) continue;
            d0 = static_cast<float>(std::min(i0, i1)) - 0.5f;
            d1 = static_cast<float>(std::max(i0, i1)) + 0.5f;
        } else {
            if (!ParseFullFloat(a, d0) || !ParseFullFloat(b, d1)) continue;
            if (d0 > d1) std::swap(d0, d1);
        }
        found = true;
        break;
    }
    if (!found) return false;
    float mn, mx;
    ds.columnRange(col, mn, mx);
    n0 = DataToNorm(d0, mn, mx);
    n1 = DataToNorm(d1, mn, mx);
    return true;
}

static std::string ExpandUserPath(const std::string& path) {
    if (path != "~" && path.rfind("~/", 0) != 0)
        return path;
    wxString home = wxGetHomeDir();
    const auto utf = home.ToUTF8();
    std::string h(utf.data() ? utf.data() : "", utf.length());
    if (h.empty()) return path;
    if (path == "~") return h;
    return h + path.substr(1);
}

bool MainFrame::RunCommandFile(const std::string& path) {
    if (m_macroDepth >= kMaxMacroDepth) {
        LogAction("Not a command: command file nested too deeply");
        m_commandFailed = true;
        return false;
    }
    std::ifstream in(ExpandUserPath(path));
    if (!in) {
        LogAction("Not a command: cannot read " + wxString::FromUTF8(path));
        m_commandFailed = true;
        return false;
    }
    ++m_macroDepth;
    std::string raw;
    int count = 0;
    bool ok = true;
    while (std::getline(in, raw)) {
        if (!raw.empty() && raw.back() == '\r')
            raw.pop_back();
        wxString line = wxString::FromUTF8(raw.data(), raw.size());
        if (line.empty() && !raw.empty()) {
            LogAction("Not a command: file line is not valid text");
            ok = false;
            break;
        }
        line.Trim(true).Trim(false);
        if (line.empty())
            continue;
        if (++count > kMaxMacroLines) {
            LogAction(wxString::Format("Not a command: command file longer than %d lines",
                                       kMaxMacroLines));
            ok = false;
            break;
        }
        ExecuteCommand(line);
        if (m_commandFailed) {
            ok = false;
            break;
        }
    }
    --m_macroDepth;
    m_commandFailed = !ok;
    return ok;
}

void MainFrame::ExecuteCommand(const wxString& line) {
    m_commandFailed = false;
    if (line.length() > kMaxCommandChars) {
        LogAction(wxString::Format("Not a command: line longer than %zu characters",
                                   kMaxCommandChars));
        m_commandFailed = true;
        return;
    }
    wxString shown = line;
    shown.Trim(true).Trim(false);
    const auto utf = shown.ToUTF8();
    std::string text(utf.data() ? utf.data() : "", utf.length());
    auto parsed = ParseCommand(text);
    if (!parsed) {
        LogAction("Not a command: " + shown);
        m_commandFailed = true;
        return;
    }
    if (parsed->kind == CommandKind::Ignore)
        return;
    const Command& cmd = *parsed;

    auto reject = [&](const wxString& why) {
        LogAction("Not a command: " + why);
        m_commandFailed = true;
    };
    auto findCol = [&](const std::string& name) -> int {
        const auto& labels = m_dataManager.dataset().columnLabels;
        wxString want = wxString::FromUTF8(name);
        for (size_t i = 0; i < labels.size(); ++i) {
            if (wxString::FromUTF8(labels[i]).CmpNoCase(want) == 0)
                return static_cast<int>(i);
        }
        return -1;
    };
    auto findNorm = [&](const std::string& name) -> int {
        wxString want = wxString::FromUTF8(name);
        for (int i = 0; i < static_cast<int>(NormMode::COUNT); ++i) {
            if (wxString(NormModeName(static_cast<NormMode>(i))).CmpNoCase(want) == 0)
                return i;
        }
        return -1;
    };
    auto findMap = [&](const std::string& name) -> int {
        wxString want = wxString::FromUTF8(name);
        for (int i = 0; i < static_cast<int>(ColorMapType::COUNT); ++i) {
            if (wxString(ColorMapName(static_cast<ColorMapType>(i))).CmpNoCase(want) == 0)
                return i;
        }
        return -1;
    };
    auto findSymbol = [&](const std::string& name) -> int {
        wxString want = wxString::FromUTF8(name);
        for (int i = 0; i < SYMBOL_COUNT; ++i) {
            if (wxString(SymbolName(i)).CmpNoCase(want) == 0)
                return i;
        }
        return -1;
    };
    auto syncPlots = [&](int plotIndex) {
        if (!m_controlPanel) return;
        if (plotIndex < 0) {
            for (int i = 0; i < (int)m_plotConfigs.size(); ++i)
                m_controlPanel->SetPlotConfig(i, m_plotConfigs[i]);
        } else if (plotIndex < (int)m_plotConfigs.size()) {
            m_controlPanel->SetPlotConfig(plotIndex, m_plotConfigs[plotIndex]);
        }
    };

    int plot = 0;
    bool all = false;
    auto resolvePlot = [&]() -> bool {
        if (cmd.scope == CommandScope::All ||
            (cmd.scope == CommandScope::Unspecified && m_activePlot < 0)) {
            if (m_plotConfigs.empty()) {
                reject(shown);
                return false;
            }
            plot = kAllPlots;
            all = true;
            return true;
        }
        int idx = m_activePlot;
        if (cmd.scope == CommandScope::Plot) {
            if (cmd.row < 1 || cmd.col < 1 || cmd.col > m_gridCols || cmd.row > m_gridRows) {
                reject(shown);
                return false;
            }
            idx = (cmd.row - 1) * m_gridCols + (cmd.col - 1);
        }
        if (idx < 0 || idx >= (int)m_plotConfigs.size()) {
            reject(shown);
            return false;
        }
        plot = idx;
        all = false;
        return true;
    };

    switch (cmd.kind) {
    case CommandKind::Ignore:
        return;
    case CommandKind::RunFile:
        RunCommandFile(cmd.xName);
        return;
    case CommandKind::GridLines:
        if (!resolvePlot()) return;
        if (m_controlPanel->onGridLinesChanged)
            m_controlPanel->onGridLinesChanged(plot, cmd.on);
        if (all) m_controlPanel->SetAllGridLines(cmd.on);
        else syncPlots(plot);
        return;
    case CommandKind::ShowUnselected:
        if (!resolvePlot()) return;
        if (m_controlPanel->onShowUnselectedChanged)
            m_controlPanel->onShowUnselectedChanged(plot, cmd.on);
        if (all) m_controlPanel->SetAllShowUnselected(cmd.on);
        else syncPlots(plot);
        return;
    case CommandKind::Histograms:
        if (!resolvePlot()) return;
        if (m_controlPanel->onShowHistogramsChanged)
            m_controlPanel->onShowHistogramsChanged(plot, cmd.on);
        if (all) m_controlPanel->SetAllHistograms(cmd.on);
        else syncPlots(plot);
        return;
    case CommandKind::HoverDetails:
        m_controlPanel->SetGlobalTooltip(cmd.on);
        if (m_controlPanel->onGlobalTooltipChanged)
            m_controlPanel->onGlobalTooltipChanged(cmd.on);
        return;
    case CommandKind::DeferRedraws:
        m_controlPanel->SetDeferRedrawsUi(cmd.on);
        if (m_controlPanel->onDeferRedrawsChanged)
            m_controlPanel->onDeferRedrawsChanged(cmd.on);
        return;
    case CommandKind::RandomizeAxes:
        if (!resolvePlot()) return;
        if (m_controlPanel->onRandomizeAxes)
            m_controlPanel->onRandomizeAxes(plot);
        if (all) m_controlPanel->ResetAllAxisDropdowns();
        return;
    case CommandKind::ResetRotation:
        if (!resolvePlot()) return;
        for (int ax = 0; ax < 3; ++ax)
            m_controlPanel->SetPlotSpinRock(plot, ax, false, false);
        if (all) {
            for (int ax = 0; ax < 3; ++ax) {
                m_controlPanel->SetAllRotation(ax, 0);
                m_controlPanel->SetAllSpinRock(ax, false, false);
            }
        }
        if (m_controlPanel->onRotationZeroed)
            m_controlPanel->onRotationZeroed(plot, true, true, true);
        return;
    case CommandKind::Rotate: {
        if (!resolvePlot()) return;
        int deg = std::clamp(static_cast<int>(std::lround(cmd.f0)), -360, 360);
        m_controlPanel->SetPlotSpinRock(plot, cmd.axis, false, false);
        if (all) m_controlPanel->SetAllRotation(cmd.axis, deg);
        float angle = static_cast<float>(deg);
        if (cmd.axis == 1) {
            if (m_controlPanel->onRotationXChanged)
                m_controlPanel->onRotationXChanged(plot, angle, false);
        } else if (cmd.axis == 2) {
            if (m_controlPanel->onRotationZChanged)
                m_controlPanel->onRotationZChanged(plot, angle, false);
        } else if (m_controlPanel->onRotationChanged) {
            m_controlPanel->onRotationChanged(plot, angle, false);
        }
        syncPlots(plot);
        return;
    }
    case CommandKind::SpinRock:
        if (!resolvePlot()) return;
        m_controlPanel->SetPlotSpinRock(plot, cmd.axis, cmd.spinning, cmd.rocking);
        if (all) m_controlPanel->SetAllSpinRock(cmd.axis, cmd.spinning, cmd.rocking);
        if (m_controlPanel->onSpinRockChanged)
            m_controlPanel->onSpinRockChanged(plot, cmd.axis, cmd.spinning, cmd.rocking);
        return;
    case CommandKind::Axis: {
        if (!resolvePlot()) return;
        int x = kLeaveField, y = kLeaveField;
        if (cmd.hasX) {
            x = findCol(cmd.xName);
            if (x < 0) { reject("unknown column '" + wxString::FromUTF8(cmd.xName) + "'"); return; }
        }
        if (cmd.hasY) {
            y = findCol(cmd.yName);
            if (y < 0) { reject("unknown column '" + wxString::FromUTF8(cmd.yName) + "'"); return; }
        }
        if (m_controlPanel->onAxisChanged)
            m_controlPanel->onAxisChanged(plot, x, y);
        if (all) m_controlPanel->SetAllAxisColumn(cmd.hasX, x, cmd.hasY, y);
        return;
    }
    case CommandKind::AxisLock: {
        if (!resolvePlot()) return;
        int xLock = cmd.hasX ? (cmd.on ? 1 : 0) : kLeaveField;
        int yLock = cmd.hasY ? (cmd.reversed ? 1 : 0) : kLeaveField;
        if (m_controlPanel->onAxisLockChanged)
            m_controlPanel->onAxisLockChanged(plot, xLock, yLock);
        if (all) m_controlPanel->SetAllLock(cmd.hasX, xLock, cmd.hasY, yLock);
        return;
    }
    case CommandKind::Normalization: {
        if (!resolvePlot()) return;
        int x = kLeaveField, y = kLeaveField;
        if (cmd.hasX) {
            x = findNorm(cmd.xName);
            if (x < 0) { reject("unknown normalization '" + wxString::FromUTF8(cmd.xName) + "'"); return; }
        }
        if (cmd.hasY) {
            y = findNorm(cmd.yName);
            if (y < 0) { reject("unknown normalization '" + wxString::FromUTF8(cmd.yName) + "'"); return; }
        }
        if (m_controlPanel->onNormChanged)
            m_controlPanel->onNormChanged(plot, x, y);
        if (all) m_controlPanel->SetAllNorm(cmd.hasX, x, cmd.hasY, y);
        return;
    }
    case CommandKind::ZAxis: {
        if (!resolvePlot()) return;
        int zCol = kLeaveZ;
        int zNorm = kLeaveField;
        if (cmd.hasX) {
            if (cmd.zNone) zCol = -1;
            else {
                zCol = findCol(cmd.xName);
                if (zCol < 0) { reject("unknown column '" + wxString::FromUTF8(cmd.xName) + "'"); return; }
            }
        }
        if (cmd.hasY) {
            zNorm = findNorm(cmd.yName);
            if (zNorm < 0) { reject("unknown normalization '" + wxString::FromUTF8(cmd.yName) + "'"); return; }
        }
        if (m_controlPanel->onZAxisChanged)
            m_controlPanel->onZAxisChanged(plot, zCol, zNorm);
        if (all) m_controlPanel->SetAllZ(cmd.hasX, zCol, cmd.hasY, zNorm);
        return;
    }
    case CommandKind::PointSize: {
        if (!resolvePlot()) return;
        float size = std::clamp(cmd.f0, 0.5f, 30.0f);
        size = std::round(size * 10.0f) / 10.0f;
        if (all) {
            m_controlPanel->SetGlobalPointSize(size);
            if (m_controlPanel->onGlobalPointSizeChanged)
                m_controlPanel->onGlobalPointSizeChanged(size);
            syncPlots(kAllPlots);
        } else {
            if (m_controlPanel->onPointSizeChanged)
                m_controlPanel->onPointSizeChanged(plot, size);
            syncPlots(plot);
        }
        return;
    }
    case CommandKind::Opacity: {
        if (!resolvePlot()) return;
        int pct = std::clamp(static_cast<int>(std::lround(cmd.f0)), 1, 100);
        if (all) m_controlPanel->SetAllOpacityPercent(pct);
        if (m_controlPanel->onOpacityChanged)
            m_controlPanel->onOpacityChanged(plot, static_cast<float>(pct) / 100.0f);
        if (!all) syncPlots(plot);
        return;
    }
    case CommandKind::HistBins: {
        if (!resolvePlot()) return;
        int bins = std::clamp(cmd.intVal, 2, 512);
        if (all) {
            m_controlPanel->SetGlobalHistBins(bins);
            if (m_controlPanel->onGlobalHistBinsChanged)
                m_controlPanel->onGlobalHistBinsChanged(bins);
            syncPlots(kAllPlots);
        } else {
            if (m_controlPanel->onHistBinsChanged)
                m_controlPanel->onHistBinsChanged(plot, bins);
            syncPlots(plot);
        }
        return;
    }
    case CommandKind::Colormap: {
        int map = findMap(cmd.xName);
        if (map < 0) { reject("unknown colormap '" + wxString::FromUTF8(cmd.xName) + "'"); return; }
        int var = 0;
        if (wxString::FromUTF8(cmd.yName).CmpNoCase("density") != 0 &&
            wxString::FromUTF8(cmd.yName).CmpNoCase("(density)") != 0) {
            int col = findCol(cmd.yName);
            if (col < 0) { reject("unknown column '" + wxString::FromUTF8(cmd.yName) + "'"); return; }
            var = col + 1;
        }
        m_controlPanel->SetColorMapUi(map, var, cmd.reversed);
        if (m_controlPanel->onColorMapChanged)
            m_controlPanel->onColorMapChanged(map, var, cmd.reversed);
        return;
    }
    case CommandKind::AdditiveBlending:
        m_controlPanel->SetAdditiveUi(cmd.on);
        if (m_controlPanel->onAdditiveSelectedChanged)
            m_controlPanel->onAdditiveSelectedChanged(cmd.on);
        return;
    case CommandKind::Background: {
        int pct = std::clamp(static_cast<int>(std::lround(cmd.f0)), 0, 50);
        m_controlPanel->SetBackgroundUi(pct);
        if (m_controlPanel->onBackgroundChanged)
            m_controlPanel->onBackgroundChanged(static_cast<float>(pct) / 100.0f);
        return;
    }
    case CommandKind::ActivePlot:
        if (cmd.scope != CommandScope::Plot || !resolvePlot()) {
            if (cmd.scope != CommandScope::Plot) reject(shown);
            return;
        }
        if (m_controlPanel->onTabSelected)
            m_controlPanel->onTabSelected(plot);
        return;
    case CommandKind::AllPlotsHighlighted:
        m_controlPanel->ShowAllPlotsPage();
        if (m_controlPanel->onAllSelected)
            m_controlPanel->onAllSelected();
        return;
    case CommandKind::GridResize:
        if (cmd.row < 1 || cmd.col < 1) { reject(shown); return; }
        if (cmd.row != m_gridRows || cmd.col != m_gridCols) {
            m_gridRows = cmd.row;
            m_gridCols = cmd.col;
            RebuildGrid();
        }
        LogAction(wxString::Format("Grid resized to %d x %d", m_gridRows, m_gridCols));
        return;
    case CommandKind::ActiveBrush: {
        int b = cmd.unselectedBrush ? 0 : cmd.intVal;
        if (b < 0 || b >= CP_NUM_BRUSHES) { reject(shown); return; }
        m_controlPanel->SelectBrush(b);
        return;
    }
    case CommandKind::BrushColor: {
        if (cmd.intVal < 0 || cmd.intVal >= CP_NUM_BRUSHES) { reject(shown); return; }
        auto cl = [](float v) { return std::clamp(v, 0.0f, 1.0f); };
        m_controlPanel->ApplyBrushColor(cmd.intVal, cl(cmd.f0), cl(cmd.f1), cl(cmd.f2), cl(cmd.f3));
        return;
    }
    case CommandKind::BrushSymbol: {
        if (cmd.intVal < 0 || cmd.intVal >= CP_NUM_BRUSHES) { reject(shown); return; }
        int sym = findSymbol(cmd.xName);
        if (sym < 0) { reject("unknown symbol '" + wxString::FromUTF8(cmd.xName) + "'"); return; }
        m_controlPanel->SetBrushSymbolUi(cmd.intVal, sym);
        if (m_controlPanel->onBrushSymbolChanged)
            m_controlPanel->onBrushSymbolChanged(cmd.intVal, sym);
        return;
    }
    case CommandKind::BrushSizeOffset: {
        if (cmd.intVal < 0 || cmd.intVal >= CP_NUM_BRUSHES) { reject(shown); return; }
        float off = std::clamp(cmd.f0, -10.0f, 20.0f);
        off = std::round(off * 100.0f) / 100.0f;
        m_controlPanel->SetBrushSizeUi(cmd.intVal, off);
        if (m_controlPanel->onBrushSizeOffsetChanged)
            m_controlPanel->onBrushSizeOffsetChanged(cmd.intVal, off);
        return;
    }
    case CommandKind::BrushOpacityOffset: {
        if (cmd.intVal < 0 || cmd.intVal >= CP_NUM_BRUSHES) { reject(shown); return; }
        float off = std::clamp(cmd.f0, -100.0f, 100.0f);
        off = std::round(off);
        m_controlPanel->SetBrushOpacityUi(cmd.intVal, off);
        if (m_controlPanel->onBrushOpacityOffsetChanged)
            m_controlPanel->onBrushOpacityOffsetChanged(cmd.intVal, off);
        return;
    }
    case CommandKind::BrushReset: {
        if (cmd.intVal < 0 || cmd.intVal >= CP_NUM_BRUSHES) { reject(shown); return; }
        int sym = (cmd.intVal == 0) ? SYMBOL_CIRCLE : (cmd.intVal - 1) % SYMBOL_COUNT;
        m_controlPanel->SetBrushSymbolUi(cmd.intVal, sym);
        m_controlPanel->SetBrushSizeUi(cmd.intVal, 0.0f);
        m_controlPanel->SetBrushOpacityUi(cmd.intVal, 0.0f);
        if (m_controlPanel->onBrushReset)
            m_controlPanel->onBrushReset(cmd.intVal);
        if (cmd.intVal < (int)m_brushColors.size()) {
            const auto& c = m_brushColors[cmd.intVal];
            m_controlPanel->SetBrushButtonColor(cmd.intVal, c.r, c.g, c.b);
        }
        return;
    }
    case CommandKind::BrushRect: {
        if (cmd.scope == CommandScope::All) { reject(shown); return; }
        if (!resolvePlot()) return;
        const auto& ds = m_dataManager.dataset();
        if (ds.numRows == 0 || plot < 0 || plot >= (int)m_plotConfigs.size()) {
            reject(shown);
            return;
        }
        if (cmd.brush < 1 || cmd.brush >= CP_NUM_BRUSHES) { reject(shown); return; }
        const auto& cfg = m_plotConfigs[plot];
        float x0, x1, y0, y1;
        if (!RangeToNorm(ds, cfg.xCol, cmd.xName, x0, x1) ||
            !RangeToNorm(ds, cfg.yCol, cmd.yName, y0, y1)) {
            reject(shown);
            return;
        }
        if (m_activeBrush != cmd.brush)
            m_controlPanel->SelectBrush(cmd.brush);
        SetActivePlot(plot);
        HandleBrushRect(plot, x0, y0, x1, y1, cmd.axis);
        return;
    }
    case CommandKind::ClearSelection:
        if (m_controlPanel->onClearSelection)
            m_controlPanel->onClearSelection();
        return;
    case CommandKind::InvertSelection:
        if (m_controlPanel->onInvertSelection)
            m_controlPanel->onInvertSelection();
        return;
    }
}

void MainFrame::LogAction(const wxString& line) {
    if (!m_logPanel) return;
    CallAfter([this, line]() {
        if (m_logPanel) m_logPanel->Log(line);
        });
}

void MainFrame::LogActionThrottled(const wxString& key, const wxString& text) {
    if (!m_logThrottle) return;
    m_logThrottle->Record(key, text);
}

bool MainFrame::LogIsVisible() const {
    return m_logSizer && m_logPanel && m_logSizer->IsShown(m_logPanel);
}

void MainFrame::LogPlotSashIfVisible() {
    if (!LogIsVisible()) return;

    wxString msg;
    if (m_dragCol >= 0 && m_dragCol + 1 < (int)m_colWidths.size()) {
        msg += wxString::Format("columns %d|%d: %.0f%% / %.0f%%",
            m_dragCol + 1, m_dragCol + 2,
            m_colWidths[m_dragCol] * 100.0,
            m_colWidths[m_dragCol + 1] * 100.0);
    }
    if (m_dragRow >= 0 && m_dragRow + 1 < (int)m_rowHeights.size()) {
        if (!msg.empty())
            msg += ", ";
        msg += wxString::Format("rows %d|%d: %.0f%% / %.0f%%",
            m_dragRow + 1, m_dragRow + 2,
            m_rowHeights[m_dragRow] * 100.0,
            m_rowHeights[m_dragRow + 1] * 100.0);
    }
    if (msg.empty()) return;

    LogActionThrottled("plotsash", "Plot sash " + msg);
}

wxString MainFrame::ColName(size_t col) const {
    const auto& labels = m_dataManager.dataset().columnLabels;
    if (col < labels.size())
        return wxString::FromUTF8(labels[col]);
    return wxString::Format("(col %zu)", col);
}

wxString MainFrame::PlotLoc(int plotIndex) const {
    int r = plotIndex / m_gridCols + 1;
    int c = plotIndex % m_gridCols + 1;
    return wxString::Format("plot(%d,%d)", r, c);
}

// Format a [lo,hi] data-space range for one axis, showing category names
// for categorical columns (mirrors the onSelectionDrag status bar formatting).
void MainFrame::LogViewChange(int plotIndex, const char* op, bool throttled) {
    if (plotIndex < 0 || plotIndex >= (int)m_canvases.size() ||
        plotIndex >= (int)m_plotConfigs.size())
        return;
    const auto& ds = m_dataManager.dataset();
    const auto& cfg = m_plotConfigs[plotIndex];
    auto* canvas = m_canvases[plotIndex];
    float zoomX = canvas->GetZoomX();
    float zoomY = canvas->GetZoomY();
    if (zoomX <= 0.0f) zoomX = 1.0f;
    if (zoomY <= 0.0f) zoomY = 1.0f;
    float x0 = canvas->GetPanX() - 1.0f / zoomX;
    float x1 = canvas->GetPanX() + 1.0f / zoomX;
    float y0 = canvas->GetPanY() - 1.0f / zoomY;
    float y1 = canvas->GetPanY() + 1.0f / zoomY;

    auto toDataRange = [&](float lo, float hi, size_t col) -> wxString {
        if (ds.numCols == 0 || col >= ds.numCols)
            return wxString::Format("%.4g, %.4g", lo, hi);
        float mn, mx;
        ds.columnRange(col, mn, mx);
        float span = mx - mn;
        if (span == 0.0f) span = 1.0f;
        float loD = mn + ((std::min(lo, hi) + 0.9f) / 1.8f) * span;
        float hiD = mn + ((std::max(lo, hi) + 0.9f) / 1.8f) * span;
        return LogAxisRange(loD, hiD, col);
    };

    wxString msg = wxString::Format("%s on %s: X [%s] Y [%s]",
        wxString(op), PlotLoc(plotIndex),
        toDataRange(x0, x1, cfg.xCol), toDataRange(y0, y1, cfg.yCol));
    if (throttled)
        LogActionThrottled(wxString::Format("view_%d", plotIndex), msg);
    else
        LogAction(msg);
}

wxString MainFrame::LogAxisRange(float lo, float hi, size_t col) const {
    const auto& ds = m_dataManager.dataset();
    auto fmtVal = [&](float val) -> wxString {
        if (col < ds.columnMeta.size() && ds.columnMeta[col].isCategorical) {
            const auto& cats = ds.columnMeta[col].categories;
            if (!cats.empty()) {
                int idx = std::max(0, std::min(static_cast<int>(std::round(val)),
                                               static_cast<int>(cats.size()) - 1));
                return wxString::FromUTF8(cats[idx]);
             }
         }
        return wxString::Format("%.4g", val);
     };
    return fmtVal(lo) + ", " + fmtVal(hi);
}

void MainFrame::OnToggleLog(wxCommandEvent&) {
    if (!m_logSizer || !m_logPanel) return;
    bool shown = m_logSizer->IsShown(m_logPanel);
    m_logSizer->Show(m_logPanel, !shown);
    if (m_logSash)
        m_logSizer->Show(m_logSash, !shown);
    if (!shown)
        ApplyLogWidth(m_logWidth);
    else
        m_logSizer->Layout();
    m_logPanel->Refresh();
    LogAction(shown ? "Actions log hidden" : "Actions log shown");
}

void MainFrame::ApplyLogWidth(int width) {
    if (!m_logPanel || !m_logSizer) return;

    int reserved = GRID_GAP + MIN_CELL_W;
    if (m_controlPanel)
        reserved += m_controlPanel->GetSize().GetWidth();
    int maxW = GetClientSize().GetWidth() - reserved;
    if (maxW < MIN_LOG_W)
        maxW = MIN_LOG_W;

    m_logWidth = std::max(MIN_LOG_W, std::min(width, maxW));
    m_logPanel->SetMinSize(wxSize(m_logWidth, 120));
    m_logSizer->Layout();
}

void MainFrame::EndLogSashDrag() {
    if (m_draggingLogSash && m_logSash && m_logSash->HasCapture())
        m_logSash->ReleaseMouse();
    m_draggingLogSash = false;
}

void MainFrame::OnLogSashCaptureLost(wxMouseCaptureLostEvent&) {
    m_draggingLogSash = false;
}

void MainFrame::OnLogSashMouse(wxMouseEvent& event) {
    if (!m_logSash || !m_logPanel) return;

    if (event.LeftDown()) {
        m_draggingLogSash = true;
        m_logSashDragStartScreenX = m_logSash->ClientToScreen(event.GetPosition()).x;
        m_logWidthStart = m_logPanel->GetClientSize().GetWidth();
        if (!m_logSash->HasCapture())
            m_logSash->CaptureMouse();
    } else if (event.Dragging() && m_draggingLogSash) {
        int nowX = m_logSash->ClientToScreen(event.GetPosition()).x;
        ApplyLogWidth(m_logWidthStart - (nowX - m_logSashDragStartScreenX));
        LogActionThrottled("logw",
            wxString::Format("Log panel width: %d", m_logWidth));
    } else if (event.LeftUp()) {
        EndLogSashDrag();
    }
}
