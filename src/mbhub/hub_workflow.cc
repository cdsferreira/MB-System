/*--------------------------------------------------------------------
 *    The MB-system:  hub_workflow.cc  26/12/2026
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

#include "hub_workflow.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

namespace hub {

QString replaceSettings(QString pattern, const QHash<QString, QString> &settings) {
  static const QRegularExpression re(QString(kExpansion) + "(?:([A-Za-z_]\\w*)|\\{([A-Za-z_]\\w*)\\})");
  QRegularExpressionMatch m;
  int from = 0;
  while ((m = re.match(pattern, from)).hasMatch()) {
    const QString name = m.captured(1) + m.captured(2);
    if (settings.contains(name)) {
      pattern.replace(m.capturedStart(), m.capturedLength(), settings[name]);
      from = m.capturedStart() + settings[name].size();
    }
    else
      from = m.capturedEnd();
  }
  return pattern.replace(kExpansion, '$');
}

namespace {

/* what an earlier node has written */
struct Resource {
  int node = -1, pin = -1;
  QString content; // datalist: the files in it
  QString yields;  // script: the file it makes
};

/* the values of a command, for the file names in its description */
struct Values {
  const Node &node;
  const QHash<QString, QString> &settings;

  /* option, option=value or !option */
  bool has(const QString &condition) const {
    if (condition.startsWith('!'))
      return !has(condition.mid(1));
    const QString key = condition.section('=', 0, 0);
    for (const Argument &a : node.arguments)
      if (a.key == key && (key == condition || a.value.value == condition.mid(key.size() + 1)))
        return true;
    return false;
  }
  /* true without a condition; a list: one of them is enough */
  bool allow(const QJsonValue &when) const {
    if (when.isString())
      return has(when.toString());
    for (const QJsonValue &v : when.toArray())
      if (has(v.toString()))
        return true;
    return !when.isArray();
  }
  /* the last one counts, as in the programs */
  QString value(const QString &name) const {
    if (name == ">" || name == "<")
      return replaceSettings((name == ">" ? node.redirected_output : node.redirected_input).pattern, settings);
    const QString key = name.section('[', 0, 0), start = valueStart(name);
    QString v;
    int position = 0;
    for (const Argument &a : node.arguments) {
      if (key.startsWith('#') && a.key.isEmpty() && !a.unknown && ++position == key.mid(1).toInt())
        return replaceSettings(a.value.pattern, settings);
      if (!a.key.isEmpty() && a.key == key && a.value.pattern.startsWith(start))
        v = replaceSettings(a.value.pattern.mid(start.size()), settings);
    }
    return v;
  }
  /* {option}, {option:default}, {option|other option}, {option[start]} for a value that begins
   * with start, {>} and {<}; empty if a value is missing */
  QString fill(QString text, bool *used_default) const {
    static const QRegularExpression re("\\{([^{}]+)\\}");
    QRegularExpressionMatch m;
    int from = 0;
    while ((m = re.match(text, from)).hasMatch()) {
      const QString inner = m.captured(1);
      const int colon = inner.indexOf(':', inner.lastIndexOf(']') + 1);
      QString v;
      for (const QString &key : inner.left(colon < 0 ? inner.size() : colon).split('|'))
        if (v.isEmpty())
          v = value(key);
      if (v.isEmpty() && colon >= 0) {
        v = inner.mid(colon + 1);
        *used_default = true;
      }
      if (v.isEmpty())
        return {};
      text.replace(m.capturedStart(), m.capturedLength(), v);
      from = m.capturedStart() + v.size();
    }
    return text.isEmpty() ? text : QDir::cleanPath(text);
  }
  /* the first option of the text that has a value, else the first one with its default */
  void findOrigin(const QString &text, Pin *pin) const {
    static const QRegularExpression re("\\{([^{}]+)\\}");
    const QRegularExpressionMatch m = re.match(text);
    if (!m.hasMatch())
      return;
    const QString inner = m.captured(1);
    const int colon = inner.indexOf(':', inner.lastIndexOf(']') + 1);
    const QStringList keys = inner.left(colon < 0 ? inner.size() : colon).split('|');
    pin->bare = m.captured(0) == text;
    pin->from = keys.first();
    pin->stem = colon < 0 ? QString() : inner.mid(colon + 1);
    for (const QString &key : keys)
      if (const QString v = value(key); !v.isEmpty()) {
        pin->from = key;
        pin->stem = v;
        pin->given = true;
        return;
      }
  }
};

const QString kFilesIn = QStringLiteral("files in ");

/* the files that programs keep beside each swath file: x.mb59 -> x.mb59.esf */
QString besideName(const QString &content, const QString &suffix) {
  return content.isEmpty() ? QString() : content.contains(kFilesIn) ? suffix + " of " + content : content + suffix;
}

/* the file names of an output: "file", or if its option is not set "else"
 * without the ending "strip"; "suffix" is added if it is missing */
QString outputName(const QJsonValue &output, const Values &values, bool *used_default) {
  QString name = values.fill(output["file"].toString(), used_default);
  if (name.isEmpty() && output["else"].isString()) {
    name = values.fill(output["else"].toString(), used_default);
    if (!name.isEmpty()) {
      *used_default = true;
      name.remove(QRegularExpression(output["strip"].toString("(?!)")));
    }
  }
  bool unused = false;
  const QString suffix = values.fill(output["suffix"].toString(), &unused);
  return name.isEmpty() || name.endsWith(suffix) ? name : name + suffix;
}

/* The names that mbprocess gives its output: x.mb59 -> xp.mb59 */
QString processedName(const QString &content) {
  static const QHash<QString, QString> formats = {{".all", ".mb58"}, {".kmall", ".mb261"}, {".s7k", ".mb89"}};
  if (content.isEmpty())
    return {};
  if (content.startsWith(kFilesIn))
    return "processed " + content;
  const int dot = content.lastIndexOf('.');
  if (dot < 0)
    return content + "p.*";
  const QString suffix = content.mid(dot);
  return content.left(dot) + "p" + formats.value(suffix.toLower(), suffix);
}

bool isDatalist(const QString &file) { return file.endsWith(".mb-1"); }

/* the swath files that a datalist names, or the swath file itself */
QString contentOf(const QString &file, const QHash<QString, Resource> &made) {
  if (!isDatalist(file))
    return file;
  const auto it = made.constFind(file);
  if (it != made.constEnd() && !it->content.isEmpty())
    return it->content;
  if (file.endsWith("p.mb-1")) // the name that mbdatalist -Z gives
    return processedName(contentOf(file.left(file.size() - 6) + ".mb-1", made));
  return kFilesIn + file;
}

bool matchesWildcard(const QString &name, const QString &wildcard) {
  const QRegularExpression re(QRegularExpression::wildcardToRegularExpression(wildcard));
  return re.isValid() && re.match(name).hasMatch(); // "[[" is not valid
}

/* the file as an earlier step has made it: by its name, or one of several, x.mb59 of *.mb59 */
QString madeName(const QString &file, const QHash<QString, Resource> &made) {
  if (made.contains(file) || file.isEmpty() || file.contains(kFilesIn))
    return file;
  QString found = file;
  int node = -1;
  for (auto it = made.constBegin(); it != made.constEnd(); ++it) {
    if (it->node <= node || it.key().contains(kFilesIn) || it.key().contains('*') == file.contains('*'))
      continue;
    const bool several = it.key().contains('*');
    if (matchesWildcard(several ? file : it.key(), several ? it.key() : file)) {
      found = it.key();
      node = it->node;
    }
  }
  return found;
}

} // namespace

/* the names that mbpreprocess gives its output: x.all -> x.mb59, x.mb59 -> xr.mb59 */
QString preprocessedName(const QString &content) {
  static const QHash<QString, QString> formats = {
      {".all", ".mb59"}, {".mb58", ".mb59"}, {".kmall", ".mb261"}, {".s7k", ".mb89"}};
  if (content.isEmpty())
    return {};
  if (content.startsWith(kFilesIn))
    return "preprocessed " + content;
  const int dot = content.lastIndexOf('.');
  if (dot < 0)
    return content + ".mb*";
  const QString suffix = content.mid(dot);
  return content.left(dot) + formats.value(suffix.toLower(), "r" + suffix);
}

QString valueStart(const QString &key) { return key.contains('[') ? key.section('[', 1).chopped(1) : QString(); }

Workflow Workflow::fromText(const QString &text, const Catalog &catalog) {
  Workflow w;
  w.catalog_ = &catalog;
  w.script_ = parseScript(text);
  for (int i = 0; i < w.script_.statements.size(); i++) {
    const Statement &s = w.script_.statements[i];
    if (s.kind == StatementKind::Assignment) {
      const Word &a = s.words.first();
      const int eq = a.pattern.indexOf('=');
      w.settings_ << Setting{a.pattern.left(eq), a.pattern.mid(eq + 1).replace(kExpansion, '$'), i};
      continue;
    }
    Node n;
    n.statement = i;
    n.off = s.off;
    n.title = "Shell commands";
    if (s.kind == StatementKind::Command) {
      n.command = s.words.first().value;
      n.redirected_input = s.input;
      n.redirected_output = s.output;
      n.description = catalog.command(n.command);
      n.kind = n.description && !n.description->described.isEmpty() ? NodeKind::Described : NodeKind::Plain;
      n.title = n.description && !n.description->title.isEmpty() ? n.description->title : n.command;
      static const Command plain;
      n.arguments = (n.description ? *n.description : plain).parse(s.words.mid(1));
    }
    w.nodes_ << n;
  }
  w.link();
  w.findZones();
  return w;
}

void Workflow::link() {
  QHash<QString, QString> settings;
  QHash<QString, Resource> made;
  int next_node = 0, runs_before = -1;
  for (int i = 0; i < script_.statements.size(); i++) {
    const Statement &s = script_.statements[i];
    if (s.kind == StatementKind::Assignment) { // counts from here on, as in bash
      const QString &p = s.words.first().pattern;
      const int eq = p.indexOf('=');
      settings[p.left(eq)] = replaceSettings(p.mid(eq + 1), settings);
      continue;
    }
    const int index = next_node++;
    Node &n = nodes_[index];
    if (index > 0) {
      n.column = nodes_[index - 1].column;
      if (!n.off && runs_before >= 0)
        wires_ << Wire{runs_before, -1, index, -1};
    }
    if (!n.off)
      runs_before = index;
    if (n.kind != NodeKind::Described)
      continue;
    const Values values{n, settings};
    static const QHash<QString, QString> none;
    const Values as_written{n, none};
    int rule_index = -1;
    const QJsonObject &d = n.description->described;
    bool linked = false;
    int column = 0;
    auto addInput = [&](Pin pin) {
      const auto it = made.constFind(madeName(pin.file, made));
      if (it != made.constEnd() && !n.off) {
        pin.linked = linked = true;
        column = qMax(column, nodes_[it->node].column + 1);
        wires_ << Wire{it->node, it->pin, index, int(n.inputs.size())};
        nodes_[it->node].outputs[it->pin].linked = true;
      }
      n.inputs << pin;
    };

    QString content, yields; // of the first input
    for (const QJsonValue &v : d["inputs"].toArray()) {
      Pin pin;
      pin.rule = ++rule_index;
      pin.name = v["name"].toString();
      pin.type = v["type"].toString();
      pin.main = v["main"].toBool(true);
      if (v["content"].toString() == "suffix") {
        const QString suffix = values.value(v["option"].toString());
        pin.file = suffix.isEmpty() ? QString() : "*" + suffix;
      }
      else
        pin.file = values.fill(v["file"].toString(), &pin.is_default);
      values.findOrigin(v["file"].toString(), &pin);
      if (v["part"].isString()) { // the name is a part of the value
        const QRegularExpressionMatch m = QRegularExpression(v["part"].toString()).match(pin.file);
        pin.file = m.hasMatch() ? m.captured(1) : pin.file;
      }
      if (pin.file.isEmpty()) {
        if (pin.main && values.allow(v["when"]))
          n.inputs << pin; // shown as not set, to connect it
        continue;
      }
      if (pin.type == "datalist" && !isDatalist(pin.file))
        pin.type = "swath";
      if (content.isEmpty())
        content = contentOf(pin.file, made);
      if (yields.isEmpty())
        yields = made.value(pin.file).yields;
      const QString file = pin.file;
      addInput(pin);
      if (v["reads_listed_files"].toBool() && isDatalist(file)) {
        Pin listed;
        listed.name = "Listed files";
        listed.type = "swath";
        listed.file = contentOf(file, made);
        listed.listed = true;
        listed.main = false;
        if (made.contains(madeName(listed.file, made)))
          addInput(listed);
      }
      for (const QJsonValue &suffix : v["beside"].toArray()) {
        Pin beside;
        beside.name = "Beside the swath files";
        beside.type = "beside";
        beside.file = besideName(contentOf(file, made), suffix.toString());
        beside.listed = true;
        beside.main = false;
        const auto it = made.constFind(madeName(beside.file, made));
        if (it == made.constEnd() || n.off)
          continue;
        bool known = false;
        for (const Wire &w : wires_)
          known = known || (!w.isOrder() && w.to == index && w.from == it->node);
        if (!known)
          addInput(beside);
        break; // the first is enough: who writes edits, tides, ... enters them in the .par files too
      }
    }

    for (const QJsonValue &v : d["outputs"].toArray()) {
      if (!values.allow(v["when"]) || (!v["unless"].isUndefined() && values.allow(v["unless"])))
        continue;
      Pin pin;
      Resource r;
      pin.name = v["name"].toString();
      pin.type = v["type"].toString();
      pin.main = v["main"].toBool(true);
      const QString rule = v["content"].toString();
      const QString suffix = rule == "suffix" ? values.value(v["option"].toString()) : QString();
      const QString result = !suffix.isEmpty()        ? "*" + suffix
                             : rule == "processed"    ? processedName(content)
                             : rule == "preprocessed" ? preprocessedName(content)
                             : rule == "yields"       ? yields
                                                      : QString();
      if (v["file"].isString()) {
        pin.file = outputName(v, values, &pin.is_default);
        values.findOrigin(v["file"].toString(), &pin);
        bool unused = false;
        pin.written = outputName(v, as_written, &unused);
        if (v["rule"].toString() == "datalistp")
          for (QString *name : {&pin.file, &pin.written})
            if (isDatalist(*name))
              *name = name->left(name->size() - 5) + "p.mb-1";
        pin.content = r.content = result;
      }
      else if (v["beside"].isString())
        pin.file = besideName(QString(content).remove(QRegularExpression(v["strip"].toString("(?!)"))), v["beside"].toString());
      else
        pin.file = result;
      pin.in_survey = !v["file"].isString() && rule != "yields";
      if (pin.file.isEmpty() || pin.file == "/dev/null" || pin.file == "-")
        continue;
      pin.certain = pin.main && v["certain"].toBool(!v["beside"].isString() && !n.description->window);
      bool unused = false;
      if (v["yields"].isString())
        r.yields = values.fill(v["yields"].toString(), &unused);
      const QJsonArray makes = v["makes"].toArray(); // other ending: x.cmd makes x.ps
      if (makes.size() == 2 && pin.file.endsWith(makes[0].toString()))
        r.yields = pin.file.chopped(makes[0].toString().size()) + values.fill(makes[1].toString(), &unused);
      r.node = index;
      r.pin = n.outputs.size();
      if (!n.off)
        made[pin.file] = r;
      n.outputs << pin;
    }

    for (const QJsonValue &v : d["titles"].toArray()) {
      const bool fits = v["yields"].toBool() ? !yields.isEmpty()
                                             : values.has(v["option"].toString()) &&
                                                   (!v["value"].isString() || values.value(v["option"].toString()) == v["value"].toString());
      if (fits) {
        n.title = v["title"].toString();
        break;
      }
    }
    if (linked)
      n.column = column;
  }
}

void Workflow::setPosition(int node, QPointF position) {
  nodes_[node].position = position;
  nodes_[node].placed = true;
}

QString Workflow::rebuiltText() const {
  Script s = script_;
  for (const Node &n : nodes_)
    if (n.kind != NodeKind::Shell) {
      const Word &name = script_.statements[n.statement].words.first();
      s.statements[n.statement].text = commandText(name.raw, n.arguments) + script_.statements[n.statement].redirection;
    }
  return s.text();
}

QString Workflow::textWithArguments(int node, const QVector<Argument> &arguments, QString *error) const {
  const Node &n = nodes_[node];
  Script s = script_;
  Statement &st = s.statements[n.statement];
  st.text = commandText(st.words.first().raw, arguments) + st.redirection;
  const Script again = parseScript(st.text);
  static const Command plain;
  bool same = again.statements.size() == 1 && again.statements[0].kind == StatementKind::Command &&
              again.statements[0].redirection == st.redirection;
  if (same) {
    const QVector<Argument> read = (n.description ? *n.description : plain).parse(again.statements[0].words.mid(1));
    same = read.size() == arguments.size();
    for (int i = 0; same && i < read.size(); i++)
      same = read[i].key == arguments[i].key && read[i].value.value == arguments[i].value.value;
  }
  if (!same) {
    *error = "bash or " + n.command + " would read this differently: " + st.text.simplified();
    return {};
  }
  return s.text();
}

QVector<int> Workflow::dependents(int node) const {
  QVector<int> found;
  if (nodes_[node].off)
    return found;
  QVector<bool> hit(nodes_.size(), false);
  hit[node] = true;
  for (int i = node + 1; i < nodes_.size(); i++) {
    if (nodes_[node].kind != NodeKind::Described)
      hit[i] = true;
    for (const Wire &w : wires_)
      if (!w.isOrder() && w.to == i && hit[w.from])
        hit[i] = true;
    hit[i] = hit[i] && !nodes_[i].off;
    if (hit[i])
      found << i;
  }
  return found;
}

QHash<int, QString> Workflow::problems(int node) const {
  QHash<int, QString> found;
  const Node &n = nodes_[node];
  if (n.off || !n.description || n.description->parser == Command::None)
    return found;
  QHash<QString, QString> settings;
  for (int i = 0; i < n.statement; i++)
    if (script_.statements[i].kind == StatementKind::Assignment) {
      const QString &p = script_.statements[i].words.first().pattern;
      settings[p.section('=', 0, 0)] = replaceSettings(p.section('=', 1), settings);
    }
  for (int i = 0; i < n.arguments.size(); i++) {
    const Argument &a = n.arguments[i];
    const Option *o = n.description->optionOf(a);
    const QString value = replaceSettings(a.value.pattern, settings);
    if (value.contains(QRegularExpression("[$`]")))
      continue;
    if (a.unknown)
      found[i] = n.command + " has no option " + value;
    else if (o && a.form != Argument::Flag) {
      const QString p = valueProblem(*o, value);
      if (!p.isEmpty())
        found[i] = o->display(OptionStyle::Long) + ": " + p;
    }
  }
  return found;
}

/* true if a step that runs before may make the file: it is not reported as missing then */
static bool mayWrite(const Node &n, const QString &text, const Pin &wanted) {
  const QString name = QFileInfo(wanted.file).fileName();
  if (n.kind == NodeKind::Shell)
    return true;
  if (n.kind == NodeKind::Plain) {
    static const QStringList nothing = {"rm", "echo", "chmod", "sleep", "true", "date", "ls", "pwd", "mkdir", "open"};
    static const QStringList named = {"gmt", "cp", "mv", "ln", "touch", "cat", "sort", "awk", "sed", "grep", "head", "tail", "cut"};
    if (nothing.contains(n.command) && n.redirected_output.value.isEmpty())
      return false;
    return !(nothing + named).contains(n.command) || text.contains(QRegularExpression("[*?$`]")) || text.contains(name.section('.', 0, 0));
  }
  if (n.description->window && wanted.type != "datalist") // the user may save it there
    return true;
  if (n.command == "bash" && (n.inputs.isEmpty() || !n.inputs.first().linked)) // a script of the user
    return true;
  for (const Pin &p : n.outputs) {
    const QString output = QFileInfo(p.file).fileName();
    if (p.file.contains('$') || (p.file.contains(kFilesIn) && wanted.type != "datalist" && wanted.type != "grid"))
      return true;
    if (output.contains('*')) {
      if (matchesWildcard(name, output + "*"))
        return true;
      continue;
    }
    /* map.grd: also map_sd.grd, map.grd.cmd */
    const QString stem = output.contains('.') ? output.section('.', 0, -2) : output;
    if (!stem.isEmpty() && name.startsWith(stem) && (name.size() == stem.size() || QString("._-").contains(name[stem.size()])))
      return true;
  }
  return false;
}

QStringList Workflow::missingFiles(int node, const QVector<int> &run, const QString &folder) const {
  QStringList missing;
  const Node &n = nodes_[node];
  if (n.off || n.kind != NodeKind::Described)
    return missing;
  for (const Argument &a : n.arguments) // only the help text, or text instead of a file: bash -c
    if (a.key == "help" || a.key == "H" || (n.command == "bash" && !a.key.isEmpty()) || a.unknown)
      return missing;
  const QJsonArray rules = n.description->described["inputs"].toArray();
  auto exists = [&folder](const QString &name) {
    const QFileInfo file(QDir(folder), name.startsWith("~/") ? QDir::homePath() + name.mid(1) : name);
    if (!name.contains(QRegularExpression("[*?\\[]")))
      return file.exists();
    return file.path().contains(QRegularExpression("[*?\\[]")) ||
           !QRegularExpression(QRegularExpression::wildcardToRegularExpression(file.fileName())).isValid() ||
           !QDir(file.path()).entryList({file.fileName()}, QDir::AllEntries | QDir::Hidden).isEmpty();
  };
  for (int k = 0; k < n.inputs.size(); k++) {
    const Pin &p = n.inputs[k];
    if (p.file.isEmpty() || p.listed || p.rule < 0 || p.file.startsWith('-') || p.file.contains(kFilesIn) ||
        p.file.contains(QRegularExpression("[$`{\\n]")) || !rules[p.rule].toObject().value("must_exist").toBool(true))
      continue;
    QString name = p.file;
    if (rules[p.rule].toObject().value("content").toString() == "suffix") { // the files in a folder
      for (const Argument &a : n.arguments)
        if (a.key == "input" || a.key == "I")
          name = a.value.expands ? QString() : a.value.value + "/" + name;
      if (name.isEmpty())
        continue;
    }
    if (exists(name) || (p.type == "grid" && exists(name.section(QRegularExpression("[=?]"), 0, 0)))) // GMT: map.grd=nf
      continue;
    int maker = -1;
    for (const Wire &w : wires_)
      if (w.to == node && w.to_pin == k)
        maker = w.from;
    bool may = run.contains(maker);
    QHash<QString, QString> settings;
    for (int i = 0, s = 0; i < node && !may; s++) {
      const Statement &x = script_.statements[s];
      if (x.kind == StatementKind::Assignment) {
        const QString &t = x.words.first().pattern;
        settings[t.section('=', 0, 0)] = replaceSettings(t.section('=', 1), settings);
        continue;
      }
      if (run.contains(i)) {
        QString text;
        for (const Word &w : x.words)
          text += replaceSettings(w.pattern, settings) + ' ';
        may = mayWrite(nodes_[i], text + replaceSettings(nodes_[i].redirected_output.pattern, settings), p);
      }
      i++;
    }
    if (may)
      continue;
    missing << (name.contains('*') ? "there is no file " + name
                                   : p.name.toLower() + " " + name + (p.is_default ? ", which it reads if no file is set, is not there" : " is not there")) +
                   (maker >= 0 ? QString("; step %1 makes it").arg(maker + 1) : QString());
  }
  return missing;
}

QString Workflow::dump() const {
  QString t;
  for (const Setting &s : settings_)
    t += QString("setting %1 = %2\n").arg(s.name, s.value);
  for (const Zone &z : zones_)
    t += z.isEmpty() ? QString("zone %1: no steps\n").arg(z.name) : QString("zone %1: steps %2 to %3\n").arg(z.name).arg(z.first + 1).arg(z.last + 1);
  for (int i = 0; i < nodes_.size(); i++) {
    const Node &n = nodes_[i];
    static const char *kinds[] = {"described", "plain", "shell"};
    const QString first = script_.statements[n.statement].text.section('\n', 0, 0);
    t += QString("node %1 [%2] %3: %4 (column %5)%6\n")
             .arg(i + 1)
             .arg(kinds[int(n.kind)], n.title, n.kind == NodeKind::Shell ? first : n.command)
             .arg(n.column + 1)
             .arg(n.off ? " off" : "");
    for (const Argument &a : n.arguments)
      if (!a.key.isEmpty())
        t += QString("  option %1%2\n").arg(a.key, a.form == Argument::Flag ? "" : " = " + a.value.value);
      else
        t += QString("  %1 %2\n").arg(a.unknown ? "unknown" : "argument", a.value.value);
    const QHash<int, QString> wrong = problems(int(&n - nodes_.constData()));
    for (int i = 0; i < n.arguments.size(); i++)
      if (wrong.contains(i))
        t += "  problem: " + wrong[i] + "\n";
    for (const Pin &p : n.inputs)
      t += QString("  in  %1: %2%3%4\n")
               .arg(p.name, p.file, p.is_default ? " (default)" : "",
                    p.file.isEmpty() ? "(not set)" : p.linked ? "" : " (from outside)");
    for (const Pin &p : n.outputs)
      t += QString("  out %1: %2%3\n").arg(p.name, p.file, p.is_default ? " (default)" : "");
  }
  for (const Wire &w : wires_)
    if (!w.isOrder())
      t += QString("wire %1 -> %2: %3\n").arg(w.from + 1).arg(w.to + 1).arg(nodes_[w.from].outputs[w.from_pin].file);
  return t;
}

QByteArray Workflow::layoutJson() const {
  QJsonArray list;
  for (const Node &n : nodes_)
    list << QJsonObject{{"text", script_.statements[n.statement].text}, {"x", n.position.x()}, {"y", n.position.y()}};
  QJsonArray folded;
  for (const Zone &z : zones_)
    if (z.folded)
      folded << z.name;
  QJsonObject o{{"mbhub-layout", 1}, {"nodes", list}};
  if (!folded.isEmpty())
    o["folded"] = folded;
  return QJsonDocument(o).toJson();
}

bool Workflow::applyLayout(const QByteArray &json) {
  const QJsonObject o = QJsonDocument::fromJson(json).object();
  if (o["mbhub-layout"].toInt() != 1)
    return false;
  /* by the text of the command, in order, so that an edited script keeps the rest */
  QHash<QString, QVector<QPointF>> places;
  for (const QJsonValue &v : o["nodes"].toArray())
    places[v["text"].toString()] << QPointF(v["x"].toDouble(), v["y"].toDouble());
  for (int i = 0; i < nodes_.size(); i++) {
    QVector<QPointF> &p = places[script_.statements[nodes_[i].statement].text];
    if (!p.isEmpty())
      setPosition(i, p.takeFirst());
  }
  for (Zone &z : zones_)
    z.folded = o["folded"].toArray().contains(z.name);
  return true;
}

QString layoutPath(const QString &script_path) { return script_path + ".mbhub"; }

} // namespace hub
