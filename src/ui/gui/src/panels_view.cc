// gui: the right panels widget (Qt only).
//
// Since GUI refactor U1 this widget is the main window's
// transitional right column. It kept the Clocks and Signoff
// tabs until U10 moved Signoff to the Analysis window; only
// Clocks remains, until it moves to Analysis Timing Closure
// and the widget is deleted in U11. The other six tabs moved
// to the subwindow tabs and the dock Log in U1 (design
// section 4).
#include "panels_view.h"

#include <QPlainTextEdit>
#include <QString>

#include <iomanip>
#include <sstream>
#include <string>

#include "eos/ui/gui.h"

namespace eos::ui {

namespace {

// Formats a slack the way the registry payloads do, so the panel
// shows exactly the number the query reported.
std::string FormatSlack(double value) {
  std::ostringstream out;
  out << std::setprecision(10) << value;
  return out.str();
}

// The Clocks tab: the clock network at the stage the session
// holds. One block per clock (the clock line, the generated
// derivation, the tree lines indented by depth, the interclock
// line), then the notes. Latency is "-" at every stage in this
// unit: it exists only after CTS, from post-CTS STA, and the
// note line says so (clock-network design sections 3.3, 3.4).
std::string RenderClockNetwork(const ClockNetworkModel& model) {
  if (!model.Loaded()) {
    return "(no clock network yet: no clocks are defined in this "
           "session. Define one with create_clock or read an SDC "
           "file with read_sdc.)";
  }
  std::string notes;
  for (const std::string& note : model.notes()) {
    if (!notes.empty()) notes += "\n";
    notes += "Note: " + note;
  }
  if (model.clocks().empty()) {
    std::string out = "Clocks: none defined.";
    if (!notes.empty()) out += "\n" + notes;
    return out;
  }
  const auto unbrace = [](const std::string& value) {
    if (value.size() >= 2 && value.front() == '{' &&
        value.back() == '}') {
      return value.substr(1, value.size() - 2);
    }
    return value;
  };
  const auto find_clock = [&model](const std::string& name) {
    for (const ClockNetworkClock& clock : model.clocks()) {
      if (clock.name == name) return &clock;
    }
    return static_cast<const ClockNetworkClock*>(nullptr);
  };
  std::string stage_line = "Stage: " + model.stage();
  if (model.stage() == "constraints") {
    stage_line = "Stage: constraints only (no design walked yet)";
  } else if (model.stage() == "elaborated") {
    stage_line = "Stage: elaborated design";
  } else if (model.stage() == "mapped") {
    stage_line = "Stage: mapped design";
  }
  std::string out = stage_line + "\n";
  bool first_block = true;
  for (const ClockNetworkClock& clock : model.clocks()) {
    out += first_block ? "\n" : "";
    first_block = false;
    const std::string period =
        clock.period == "-" ? "-" : clock.period + " ns";
    const std::string waveform =
        (clock.rise == "-" || clock.fall == "-")
            ? "-"
            : "{" + clock.rise + " " + clock.fall + "}";
    const std::string skew =
        clock.skew == "none" ? "none" : clock.skew + " ns";
    out += clock.name + (clock.generated ? " (generated)" : "") +
           ": period " + period + ", waveform " + waveform +
           ", sources " + clock.sources + ", skew " + skew +
           ", sinks " + clock.sinks + ", latency -\n";
    if (clock.generated && clock.master != "-") {
      out += "  generated from " + clock.master;
      if (clock.modification != "-") {
        out += " by " + unbrace(clock.modification);
      }
      const ClockNetworkClock* master = find_clock(clock.master);
      out += ", master source " +
             (master != nullptr ? master->sources : std::string("{-}")) +
             "\n";
    }
    if (clock.tree != "none") {
      for (const ClockNetworkNode& node : clock.nodes) {
        const std::string indent(2 * (node.depth + 1), ' ');
        if (node.kind == "source") {
          out += indent + "source: " +
                 (clock.generated ? node.name : "port " + node.name) +
                 "\n";
        } else if (node.kind == "leaf" || node.kind == "divider") {
          // Node names are "<path> (<module>)": the leaf line
          // shows the local instance name and the module.
          std::string path = node.name;
          std::string module;
          const std::size_t open = node.name.rfind(" (");
          if (open != std::string::npos &&
              node.name.back() == ')') {
            path = node.name.substr(0, open);
            module = node.name.substr(open + 2, node.name.size() - open - 3);
          }
          const std::size_t slash = path.rfind('/');
          const std::string local =
              slash == std::string::npos ? path : path.substr(slash + 1);
          out += indent + local + " (" + module + "), " + node.count +
                 (node.count == "1" ? " sink" : " sinks");
          if (node.generates != "-") {
            out += ", generates " + node.generates;
          }
          out += "\n";
        } else if (node.kind == "buffer") {
          out += indent + node.name + " pin " + node.pin + ", buffer\n";
        } else {  // sink
          out += indent + node.name + " pin " + node.pin;
          if (node.generates != "-") {
            out += ", generates " + node.generates;
          }
          out += "\n";
        }
      }
    }
    if (clock.generated && clock.master != "-") {
      // The interclock line prints when this clock's source
      // node is a sink of its master (the master's tree flags
      // it with generates=): the shared count comes from the
      // query's shared lines, 0 when there is no line.
      const ClockNetworkClock* master = find_clock(clock.master);
      bool source_is_sink = false;
      if (master != nullptr) {
        for (const ClockNetworkNode& node : master->nodes) {
          if (node.generates == clock.name) source_is_sink = true;
        }
      }
      if (source_is_sink) {
        long shared = 0;
        for (const ClockNetworkShared& line : model.shared()) {
          if ((line.clock == clock.master && line.other == clock.name) ||
              (line.clock == clock.name && line.other == clock.master)) {
            shared = static_cast<long>(line.count);
          }
        }
        std::string source_text = unbrace(clock.sources);
        for (const ClockNetworkNode& node : clock.nodes) {
          if (node.kind == "source") source_text = node.name;
        }
        out += "  " + clock.name + " is generated from " + source_text +
               ", a sink of " + clock.master +
               ". The two trees share " + std::to_string(shared) +
               " sinks.\n";
      }
    }
  }
  if (!notes.empty()) out += "\n" + notes + "\n";
  return out;
}

// The Clocks tab's CTS section: the session's recorded cts
// runs, appended under the clock trees when the CTS model is
// loaded, and nothing when it is not (the tab's stage line
// and notes already state the pre-CTS truth). The section is
// keyed by net name and the tree blocks above it by clock
// name; on the clocked design the two differ for the
// generated clock (net div_q, clock clk_div), so the section
// stands on its own rather than joining the blocks (F5
// design section 4.3). Counts are the record's: sinks counts
// every load pin on the net, and when some of those loads
// are not clock pins the clock-pin count is named too. A run
// whose STA leg could not analyze shows its unavailable
// statement verbatim instead of a slack line.
std::string RenderCts(const CtsModel& model) {
  if (!model.Loaded()) return "";
  std::string out = "\nCTS (this session):\n";
  for (const CtsNet& net : model.Nets()) {
    out += "  net " + net.name + ": roots " +
           std::to_string(net.roots) + ", buffers " +
           std::to_string(net.buffers) + ", sinks " +
           std::to_string(net.sinks);
    if (net.clock_sinks != net.sinks) {
      out += " (" + std::to_string(net.clock_sinks) + " clock pins)";
    }
    out += ", subnets " + std::to_string(net.subnets) +
           ", Liberty corner " + net.liberty_corner + "\n";
    for (const CtsSlack& slack : net.slacks) {
      out += "    post-CTS worst slack (" + slack.scene +
             "): " + FormatSlack(slack.worst_slack_ns) + " ns\n";
    }
    if (!net.sta_note.empty()) {
      out += "    " + net.sta_note + "\n";
    }
  }
  return out;
}

QPlainTextEdit* AddTab(QTabWidget* tabs, const char* name) {
  auto* edit = new QPlainTextEdit(tabs);
  edit->setReadOnly(true);
  tabs->addTab(edit, name);
  return edit;
}

}  // namespace

PanelsView::PanelsView(SessionView& view, QWidget* parent)
    : QTabWidget(parent), view_(view) {
  clocks_ = AddTab(this, "Clocks");
  // No Schematic tab here: the schematic lives in the center
  // panel when the diagram level is a leaf. An issue click
  // highlights the offending gate there through the highlight
  // callback set by the main window.
  Refresh();
}

void PanelsView::Refresh() {
  clocks_->setPlainText(QString::fromStdString(
      RenderClockNetwork(view_.ClockNetwork()) +
      RenderCts(view_.Cts())));
}

void PanelsView::ShowTab(int index) {
  if (index < 0 || index >= count()) return;
  setCurrentIndex(index);
}

}  // namespace eos::ui
