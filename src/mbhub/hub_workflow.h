/*--------------------------------------------------------------------
 *    The MB-system:  hub_workflow.h  26/12/2026
 *
 *    Copyright (c) 2026 by
 *    Christian dos Santos Ferreira
 *      MARUM
 *      University of Bremen
 *      Bremen Germany
 *    David W. Caress (caress@mbari.org)
 *      Monterey Bay Aquarium Research Institute
 *      Moss Landing, California, USA
 *    Dale N. Chayes
 *      Center for Coastal and Ocean Mapping
 *      University of New Hampshire
 *      Durham, New Hampshire, USA
 *
 *    MB-System was created by Caress and Chayes in 1992 at the
 *      Lamont-Doherty Earth Observatory
 *      Columbia University
 *      Palisades, NY 10964
 *
 *    See README.md file for copying and redistribution conditions.
 *--------------------------------------------------------------------*/
/* The workflow of a script: a node per command, with the files that link them. */
#ifndef HUB_WORKFLOW_H_
#define HUB_WORKFLOW_H_

#include <QPair>
#include <QHash>
#include <QPointF>
#include <QString>
#include <QVector>

#include "hub_catalog.h"
#include "hub_script.h"

namespace hub {

struct Pin {
  QString name;            // what it is: "Platform"
  QString type;            // datalist, swath, platform, grid, script, plot
  QString file;            // file name, or a pattern for several files; empty: not set yet (inputs)
  QString written;         // as file, with the settings ($NAME) of the script
  QString content;         // datalist: the files in it
  int rule = -1;           // input: its place in the description
  bool is_default = false; // not in the script: the command takes this name by itself
  bool listed = false;     // read through a datalist, or found beside the swath files
  bool certain = true;     // output: always written if the command succeeds
  bool linked = false;     // input: made by an earlier node; output: read by a later one
  bool main = true;        // shown in the node also without a link
  QString from, stem;      // the option that names it and its value: map of map.grd
  bool given = false;      // the option is in the script
  bool bare = false;       // stem is the whole name
  bool in_survey = false;  // output: beside the swath files, or swath files
  bool shown() const { return main || (linked && !listed); }
};

/* Described: files and options known; Plain: a program whose files are not described */
enum class NodeKind { Described, Plain, Shell };

struct Node {
  NodeKind kind = NodeKind::Shell;
  int statement = 0;
  QString command;
  QString title;
  const Command *description = nullptr;
  QVector<Argument> arguments;
  Word redirected_input, redirected_output; // < file, > file
  QVector<Pin> inputs, outputs;
  int column = 0; // of the first layout
  QPointF position;
  bool placed = false; // position is set
  bool off = false;    // a comment in the script: neither runs nor gives files to others
};

struct Wire {
  int from = 0, from_pin = -1; // pin -1: the running order
  int to = 0, to_pin = -1;
  bool isOrder() const { return from_pin < 0; }
};

/* A changed script. For each of its nodes the node it was before, -1 for a new one. */
struct Edit {
  QString text;
  QVector<int> from;
  QString error; // not possible, and why; text is empty then
  bool ok() const { return error.isEmpty(); }
};
/* two changes, one after the other, as one */
Edit joinEdits(const Edit &first, const Edit &second);

struct Setting {
  QString name, value;
  int statement = -1;
};

/* from deep to shallow, as the work goes from raw files to plots */
enum class Work { Prepare, Process, Edit, Grid, Show, Other };

Work workOf(const QString &command); // Other: not in the list
Work workOf(const Node &node);

/* Steps that belong together, from a line "#zone# name" to a line "#zone end#", the next zone or
 * the end of the script. */
struct Zone {
  QString name;
  int first = 0, last = -1; // nodes; last < first: no steps
  int at = 0, length = 0;   // its line in the text
  int end_at = -1, end_length = 0; // the line that ends it; -1: none
  bool folded = false;      // drawn as one box; kept with the positions
  bool isEmpty() const { return last < first; }
};

class Workflow {
public:
  /* the catalogue must outlive the workflow */
  static Workflow fromText(const QString &text, const Catalog &catalog);

  const Script &script() const { return script_; }
  const Catalog *catalog() const { return catalog_; }
  const QVector<Node> &nodes() const { return nodes_; }
  const QVector<Wire> &wires() const { return wires_; }
  const QVector<Setting> &settings() const { return settings_; }

  /* in the order of the script; steps outside of all zones are possible */
  const QVector<Zone> &zones() const { return zones_; }
  int zoneOf(int node) const; // -1: none
  void setFolded(int zone, bool on) { zones_[zone].folded = on; }

  void setPosition(int node, QPointF position);

  /* the script unchanged */
  QString text() const { return script_.text(); }
  /* every command written new from its node; comments and shell text kept */
  QString rebuiltText() const;
  /* The script with other arguments for one node. Empty, with a message, if bash or the
   * program would not read them as they are meant. */
  QString textWithArguments(int node, const QVector<Argument> &arguments, QString *error) const;

  /* Changes of the steps. Only the lines concerned change; the comment right above a step
   * moves with it and stays in the script when the step is removed. */
  Edit withArguments(int node, const QVector<Argument> &arguments) const;
  Edit withSetting(int setting, const QString &value) const;
  /* For a step whose results got other names, compared with the script before: the later steps that
   * read them by their old names read them by the new ones. "changes" gets what is changed, one line
   * a name; no text and no error: nothing to change. */
  Edit withNewNames(const Workflow &before, int node, QStringList *changes) const;
  /* Options that the program does not have and values that it cannot read, by argument; also for a
   * value that comes from a setting. What is only known when the script runs is left out. */
  QHash<int, QString> problems(int node) const;
  /* Input files that are not in the folder, if these steps run. A file that an earlier
   * one of them writes, or may write as far as that can be told, is not reported. */
  QStringList missingFiles(int node, const QVector<int> &run, const QString &folder) const;
  /* the steps whose text uses it, directly or through another setting */
  QVector<int> usersOf(int setting) const;
  Edit insertStep(int after, const QString &text) const; // after -1: at the start
  /* right above a step: below the settings, and in the same zone */
  Edit insertBefore(int node, const QString &text) const;
  Edit removeStep(int node) const;
  Edit switchSteps(const QVector<int> &nodes, bool on) const;
  Edit moveStep(int node, int to) const;                 // to: its new place in the running order
  Edit replaceStep(int node, const QString &text) const; // by any text with at least one command
  /* Zones: only their lines change. A new zone goes from this step to the end of the zone that it
   * divides, else to the next zone or the end of the script. */
  Edit startZone(int node, const QString &name) const;
  Edit endZone(int node) const; // the zone of this step, or the one before it, ends with it
  Edit renameZone(int zone, const QString &name) const;
  Edit removeZone(int zone) const; // the steps stay and join the zone before
  /* up to three zones that fit the kinds of work best, for a script without any */
  Edit suggestZones() const;
  /* Sets the option of "to" that names the file. A pin of -1 is chosen by the type. If "to"
   * runs before "from", it is moved behind it. */
  Edit connect(int from, int from_pin, int to, int to_pin, OptionStyle style) const;
  Edit disconnect(const Wire &wire) const; // takes the option away
  /* the text of a new step, with the options it needs and output names not used yet */
  QString newStep(const QString &command, OptionStyle style) const;

  /* the nodes that use what this one writes, directly or not; all later ones if that is not known */
  QVector<int> dependents(int node) const;
  /* a listing for tests and for reading in a terminal */
  QString dump() const;

  /* the node positions, saved beside the script */
  QByteArray layoutJson() const;
  bool applyLayout(const QByteArray &json);

private:
  void link();
  void findZones();
  QString withoutZone(int zone) const; // the text without its lines
  Workflow withSameSteps(const QString &text) const;
  Edit withText(const QString &text) const; // other comments, the same steps
  Edit connectAt(int from, int from_pin, int to, int rule, OptionStyle style) const;

  const Catalog *catalog_ = nullptr;
  Script script_;
  QVector<Node> nodes_;
  QVector<Wire> wires_;
  QVector<Setting> settings_;
  QVector<Zone> zones_;
};

/* with the values of the settings, as far as they are known; others keep their $ */
QString replaceSettings(QString pattern, const QHash<QString, QString> &settings);

/* the names that mbpreprocess gives its output: x.all -> x.mb59, x.mb59 -> xr.mb59 */
QString preprocessedName(const QString &name);

/* true if an input of this type can take what an output of that type gives */
bool accepts(const QString &input_type, const QString &output_type);
/* true if one of the inputs of the command can take it */
bool commandAccepts(const Command &command, const QString &output_type);

/* the file with the node positions of a script */
QString layoutPath(const QString &script_path);

} // namespace hub

#endif
