// gui: the moved panels' text renderings (internal, Qt only).
//
// The renderings the transitional subwindow hosts in the main
// window use (GUI refactor U1): Sources for the Code Editor
// tab's transitional host, Results and Opt log for the Reports
// tab, Timing with its Extraction and ECO sections for the
// Timing Paths tab. They lived in panels_view.cc's anonymous
// namespace while those were PanelsView tabs; the text is
// unchanged, so the hosts render exactly what the tabs did.
#ifndef EOS_UI_GUI_PANEL_TEXT_H_
#define EOS_UI_GUI_PANEL_TEXT_H_

#include <string>

#include "eos/ui/eco.h"
#include "eos/ui/extract.h"
#include "eos/ui/panels.h"
#include "eos/ui/timing.h"

namespace eos::ui {

std::string RenderSourcesText(const PanelsModel& panels);
std::string RenderResultsText(const PanelsModel& panels);
std::string RenderOptLogText(const PanelsModel& panels);
std::string RenderTimingText(const TimingModel& timing);
std::string RenderExtractText(const ExtractModel& model);
std::string RenderEcoText(const EcoModel& model);

}  // namespace eos::ui

#endif  // EOS_UI_GUI_PANEL_TEXT_H_
