// Viewpoints (MIT License) - See LICENSE file
#include "ViewpointsApp.h"
#include "MainFrame.h"
#include <wx/cmdline.h>
#include <wx/filename.h>
#include <wx/stdpaths.h>
#include <iostream>
#include <string>

void ViewpointsApp::OnInitCmdLine(wxCmdLineParser& parser) {
    wxApp::OnInitCmdLine(parser);
    parser.AddOption("i", "input-file", "Data file to load on startup",
                     wxCMD_LINE_VAL_STRING, wxCMD_LINE_PARAM_OPTIONAL);
    parser.AddOption("n", "number-of-rows",
                     "Maximum rows to read (default 20000000; 0 = unlimited)",
                     wxCMD_LINE_VAL_NUMBER, wxCMD_LINE_PARAM_OPTIONAL);
    parser.AddSwitch("", "stdin", "Read streaming data from stdin (pipe mode)");
    parser.AddParam("input file", wxCMD_LINE_VAL_STRING, wxCMD_LINE_PARAM_OPTIONAL);
}

bool ViewpointsApp::OnCmdLineParsed(wxCmdLineParser& parser) {
    wxString val;
    if (parser.Found("i", &val)) {
        m_inputFile = val;
    } else if (parser.GetParamCount() > 0) {
        m_inputFile = parser.GetParam(0);
    }
    m_maxRowsSpecified = parser.Found("n", &m_maxRows);
    m_stdinMode = parser.Found("stdin");
    return wxApp::OnCmdLineParsed(parser);
}

bool ViewpointsApp::OnInit() {
    if (!wxApp::OnInit())
        return false;

    wxInitAllImageHandlers();

    auto* frame = new MainFrame();
    frame->Show();

    if (m_maxRowsSpecified)
        frame->SetMaxRows(m_maxRows < 0 ? 0 : static_cast<size_t>(m_maxRows));

    if (m_stdinMode) {
        // Read header line from stdin, then start streaming
        std::string header;
        if (std::getline(std::cin, header)) {
            if (!header.empty() && header.back() == '\r')
                header.pop_back();
            frame->StartStdinReader(header);
        } else {
            wxMessageBox("No header line received on stdin", "Stdin Error",
                         wxOK | wxICON_ERROR);
        }
    } else if (!m_inputFile.empty()) {
        frame->LoadFileFromPath(m_inputFile.ToStdString());
    } else {
        wxString bundled = wxFileName(wxStandardPaths::Get().GetResourcesDir(),
                                      "nuclides-with-pictures.parquet").GetFullPath();
        if (wxFileExists(bundled)) {
            frame->LoadFileFromPath(bundled.ToStdString());
        } else if (wxFileExists("data/nuclides/nuclides-with-pictures.parquet")) {
            frame->LoadFileFromPath("data/nuclides/nuclides-with-pictures.parquet");
        } else if (wxFileExists("data/sampledata.txt")) {
            frame->LoadFileFromPath("data/sampledata.txt");
        }
    }

    return true;
}
