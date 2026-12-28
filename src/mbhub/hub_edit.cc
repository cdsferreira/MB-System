/*--------------------------------------------------------------------
 *    The MB-system:  hub_edit.cc  26/12/2026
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
/* Changes of the steps of a workflow, made in the text of its script. */
#include "hub_workflow.h"

#include <QJsonArray>
#include <QMap>
#include <QRegularExpression>
#include <QSet>

namespace hub {

namespace {

/* A statement with the parts that move with it (own, text, note) and those that belong to
 * its place in the script (head, end). */
struct Piece {
  QString head; // blank lines and other comments above
  QString own;  // the comment right above it
  QString text;
  QString note; // the comment behind it on its line
  QString end;  // the end of the line, or a ;
  int statement = -1;
  bool changed = false;
  bool off = false;
};

/* where the comment that belongs to the command starts: the last lines with text, and lines
 * with only a # around them */
int ownComment(const QString &leading) {
  const int blank_end = leading.lastIndexOf('\n') + 1; // indentation of the command
  static const QRegularExpression ruler("^#[-=*#_~]{3,}$"); // a heading for several steps, stays
  int at = blank_end;
  bool text = false, above = false;
  while (at > 0) {
    const int line = at < 2 ? 0 : int(leading.lastIndexOf('\n', at - 2)) + 1;
    const QString t = leading.mid(line, at - line).trimmed();
    if (t.isEmpty() || t.startsWith("#!") || ruler.match(t).hasMatch() || !zoneName(t).isEmpty() || t == kZoneEnd)
      break;
    if (t == "#")
      above = text;
    else if (above)
      break;
    else
      text = true;
    at = line;
  }
  return text ? at : leading.size();
}

QVector<Piece> pieces(const Script &script) {
  QVector<Piece> list;
  for (int i = 0; i < script.statements.size(); i++) {
    const Statement &s = script.statements[i];
    Piece p;
    const int own = ownComment(s.leading);
    int note = s.trailing.indexOf('\n');
    if (!s.trailing.contains('#') && s.trailing.contains(';'))
      note = s.trailing.indexOf(';');
    p.head = s.leading.left(own);
    p.own = s.leading.mid(own);
    p.text = s.text;
    p.off = s.off;
    p.note = s.trailing.left(note < 0 ? s.trailing.size() : note);
    p.end = s.trailing.mid(p.note.size());
    p.statement = i;
    list << p;
  }
  return list;
}

Edit failed(const QString &why) {
  Edit e;
  e.error = why;
  return e;
}

/* The text of the pieces, read again to make sure that bash sees the same statements. */
Edit written(QVector<Piece> list, const QString &tail, const Workflow &before) {
  Script s;
  for (int i = 0; i < list.size(); i++) {
    Piece &p = list[i];
    const bool last = i + 1 == list.size();
    if (p.off) { // on lines of its own
      if (i > 0 && !list[i - 1].end.contains('\n') && p.head.trimmed().isEmpty() && p.own.isEmpty()) {
        list[i - 1].end = "\n";
        s.statements.last().trailing = list[i - 1].note + "\n";
        p.head.clear();
      }
      while (p.own.isEmpty() && (p.head.endsWith(' ') || p.head.endsWith('\t')))
        p.head.chop(1);
      while (p.own.endsWith(' ') || p.own.endsWith('\t'))
        p.own.chop(1);
      if (!last && !p.end.contains('\n'))
        p.end = "\n";
    }
    if (p.changed && !last && !p.end.contains('\n') &&
        (!p.note.trimmed().isEmpty() || (p.text.endsWith('&') ? !p.end.trimmed().isEmpty() : p.end.trimmed().isEmpty())))
      p.end = "\n";
    if (p.changed && last && p.text.endsWith('&') && p.end.contains(';'))
      p.end = "\n";
    Statement t;
    t.leading = p.head + p.own;
    t.text = p.text;
    t.off = p.off;
    t.trailing = p.note + p.end;
    s.statements << t;
  }
  s.tail = tail;
  Edit e;
  const QString text = s.text();
  const Script again = parseScript(text);
  bool same = again.statements.size() == list.size();
  for (int i = 0; same && i < list.size(); i++)
    same = again.statements[i].text == list[i].text && again.statements[i].off == list[i].off;
  if (!same)
    return failed("Not changed: bash would read the script differently afterwards.");
  QVector<int> node(before.script().statements.size(), -1);
  for (int i = 0; i < before.nodes().size(); i++)
    node[before.nodes()[i].statement] = i;
  for (int i = 0; i < list.size(); i++)
    if (again.statements[i].kind != StatementKind::Assignment)
      e.from << (list[i].statement < 0 ? -1 : node[list[i].statement]);
  e.text = text;
  return e;
}

/* the statements of a text that a user has given, ready to stand on lines of their own */
QVector<Piece> newPieces(const QString &text) {
  const Script s = parseScript(text);
  QVector<Piece> list = pieces(s);
  for (Piece &p : list) {
    p.statement = -1;
    p.changed = true;
  }
  if (!list.isEmpty()) {
    list.first().head = list.first().head.trimmed().isEmpty() ? QString() : list.first().head;
    Piece &last = list.last();
    if (!last.end.contains('\n'))
      last.end = "\n";
    if (!s.tail.trimmed().isEmpty()) // a comment at the end
      last.end += s.tail + (s.tail.endsWith('\n') ? "" : "\n");
  }
  return list;
}

const char kNoCommand[] = "The text has no command.";

/* the option that names the file of an input: "input", or "#1" for the first argument */
QString inputKey(const QJsonValue &input) {
  if (input["option"].isString())
    return input["option"].toString();
  static const QRegularExpression re("\\{((?:[^{}:|\\[]|\\[[^\\]]*\\])+)");
  return re.match(input["file"].toString()).captured(1);
}

int argumentIndex(const Node &n, const QString &key) {
  int found = -1, position = 0;
  const QString name = key.section('[', 0, 0), start = valueStart(key);
  for (int i = 0; i < n.arguments.size(); i++) {
    const Argument &a = n.arguments[i];
    if (key.startsWith('#')) {
      if (a.key.isEmpty() && !a.unknown && ++position == key.mid(1).toInt())
        return i;
    }
    else if (a.key == name && a.value.value.startsWith(start))
      found = i; // the last one counts
  }
  return found;
}

QString nameOf(const Workflow &w, int node) { return QString("step %1 (%2)").arg(node + 1).arg(w.nodes()[node].title); }

} // namespace

bool accepts(const QString &input_type, const QString &output_type) {
  static const QSet<QString> text = {"text", "navigation", "tide", "svp"};
  return input_type == output_type || (input_type == "datalist" && output_type == "swath") ||
         (input_type == "text" && text.contains(output_type));
}

bool commandAccepts(const Command &command, const QString &output_type) {
  for (const QJsonValue &v : command.described["inputs"].toArray())
    if (accepts(v["type"].toString(), output_type))
      return true;
  return false;
}

Edit joinEdits(const Edit &first, const Edit &second) {
  if (!first.ok() || !second.ok())
    return first.ok() ? second : first;
  Edit e = second;
  for (int &f : e.from)
    f = f < 0 ? -1 : first.from[f];
  return e;
}

Edit Workflow::withArguments(int node, const QVector<Argument> &arguments) const {
  Edit e;
  e.text = textWithArguments(node, arguments, &e.error);
  if (!e.ok())
    return failed("Not changed: " + e.error);
  for (int i = 0; i < nodes_.size(); i++)
    e.from << i;
  return e;
}

/* true if bash would cut the value at blanks there: $NAME outside double quotes */
static bool usedWithoutQuotes(const QString &raw, const QString &name) {
  const QRegularExpression use("\\$\\{?" + name + "\\b");
  bool in_double = false, in_single = false;
  for (int i = 0; i < raw.size(); i++) {
    const QChar c = raw[i];
    if (c == '\\' && !in_single)
      i++;
    else if (c == '"' && !in_single)
      in_double = !in_double;
    else if (c == '\'' && !in_double)
      in_single = !in_single;
    else if (c == '$' && !in_single && !in_double &&
             use.match(raw, i, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption).hasMatch())
      return true;
  }
  return false;
}

Edit Workflow::withSetting(int setting, const QString &value) const {
  const Setting &s = settings_[setting];
  QVector<Piece> list = pieces(script_);
  if (value.contains('\n'))
    return failed("Not changed: the value must be one line.");
  if (value != s.value && value.contains(QRegularExpression("[\\s*?]"))) {
    QStringList steps;
    for (int u : usersOf(setting))
      if (usedWithoutQuotes(script_.statements[nodes_[u].statement].text, s.name))
        steps << QString::number(u + 1);
    if (!steps.isEmpty())
      return failed(QString("Not changed: %1 %2 without quotes, so bash would cut the value at a blank and replace * and ?. "
                            "Use _ instead of blanks, or write \"$%3\" in quotes there.")
                        .arg(steps.size() == 1 ? "step " + steps.first() + " uses" : "steps " + steps.join(", ") + " use", "$" + s.name, s.name));
  }
  if (value != s.value)
    list[s.statement].text = s.name + '=' + (value.isEmpty() ? QString() : quotedWord(value));
  return written(list, script_.tail, *this);
}

/* the name as a word of its own, or right behind an option: -Imap.grd, --input=map.grd, "map.grd" */
static QString withNewName(const QString &text, const QString &old, const QString &name) {
  const QRegularExpression use("(^|[\\s'\"=<>:,;(|&]|(?<=\\s)-[A-Za-z])((?:\\./)?)" + QRegularExpression::escape(old) + "(?![\\w.-])");
  QString result;
  qsizetype at = 0;
  for (auto it = use.globalMatch(text); it.hasNext();) {
    const QRegularExpressionMatch m = it.next();
    result += text.mid(at, m.capturedStart() - at) + m.captured(1) + m.captured(2) + name;
    at = m.capturedEnd();
  }
  return result + text.mid(at);
}

Edit Workflow::withNewNames(const Workflow &before, int node, QStringList *changes) const {
  Edit e;
  changes->clear();
  if (before.nodes_.size() != nodes_.size())
    return e;
  Workflow now = *this;
  QMap<QString, QString> renamed; // old and new name
  auto root = [](const QString &file) { return file.left(file.lastIndexOf('/') + 1) + file.mid(file.lastIndexOf('/') + 1).section('.', 0, 0); };
  auto compare = [&](int i) { // the outputs of a step are in the order of its description
    const QVector<Pin> &a = before.nodes_[i].outputs, &b = now.nodes_[i].outputs;
    static const QRegularExpression plain("^[\\w./+@%-]+$");
    for (int p = 0; p < a.size(); p++) {
      renamed.remove(a[p].file); // from here on it is the file of this step
      if (a.size() == b.size() && a[p].type == b[p].type && a[p].file != b[p].file && plain.match(a[p].file).hasMatch() && plain.match(b[p].file).hasMatch())
        renamed[a[p].file] = b[p].file;
    }
  };
  compare(node);
  /* by the text, not the wires: what a plain command or shell text reads is not known */
  for (int i = node + 1; i < nodes_.size() && !renamed.isEmpty(); i++) {
    if (nodes_[i].off)
      continue;
    QStringList names;
    auto change = [&](const QString &old, const QString &name) {
      QVector<Piece> list = pieces(now.script_);
      Piece &p = list[now.nodes_[i].statement];
      const QString text = withNewName(p.text, old, name);
      if (text == p.text)
        return false;
      p.text = text;
      const Edit one = written(list, now.script_.tail, now);
      if (!one.ok())
        return false;
      const Workflow next = fromText(one.text, *catalog_);
      if (next.nodes_.size() != nodes_.size())
        return false;
      now = next;
      names << old + " to " + name;
      return true;
    };
    for (auto it = renamed.cbegin(); it != renamed.cend(); ++it)
      if (change(it.key(), it.value())) { // its results that are named after the file: map_plot or map of map.grd
        const QString old = root(it.key()), name = root(it.value());
        for (const Pin &p : before.nodes_[i].outputs)
          if (old != name && p.given && !p.stem.contains('$')) {
            QString stem = p.stem;
            stem.replace(QRegularExpression("(?<![^_./-])" + QRegularExpression::escape(old) + "(?![^_.-])"), name);
            if (stem != p.stem)
              change(p.stem, stem);
          }
      }
    if (!names.isEmpty())
      *changes << QString("Step %1, %2: %3").arg(i + 1).arg(nodes_[i].title, names.join(", "));
    compare(i); // its own results may be named after what it reads
  }
  if (changes->isEmpty())
    return e;
  e.text = now.text();
  for (int i = 0; i < nodes_.size(); i++)
    e.from << i;
  return e;
}

QVector<int> Workflow::usersOf(int setting) const {
  QVector<int> users;
  QStringList names = {settings_[setting].name};
  auto uses = [&names](const QString &text) {
    return text.contains(QRegularExpression("\\$\\{?[#!]?(" + names.join('|') + ")\\b"));
  };
  int node = 0;
  for (int i = 0; i < script_.statements.size(); i++) {
    const Statement &s = script_.statements[i];
    const bool assignment = s.kind == StatementKind::Assignment;
    if (i > settings_[setting].statement && uses(s.text)) {
      if (assignment)
        names << s.text.section('=', 0, 0);
      else
        users << node;
    }
    node += !assignment;
  }
  return users;
}

Edit Workflow::insertStep(int after, const QString &text) const {
  QVector<Piece> list = pieces(script_), added = newPieces(text);
  if (added.isEmpty())
    return failed(kNoCommand);
  QString tail = script_.tail;
  int at = after >= 0 ? nodes_[after].statement + 1 : nodes_.isEmpty() ? int(list.size()) : 0;
  if (list.isEmpty()) { // the start of the file stays above
    added.first().head.prepend(tail + (tail.isEmpty() || tail.endsWith('\n') ? "" : "\n"));
    tail.clear();
  }
  else if (at == 0) {
    added.first().head.prepend(list.first().head);
    list.first().head.clear();
  }
  else {
    Piece &p = list[at - 1];
    if (p.end.contains(';'))
      added.first().head.prepend(' ');
    if (at == list.size() && !p.end.contains('\n')) // no end of line at the end of the file
      p.end = "\n";
  }
  for (int i = 0; i < added.size(); i++)
    list.insert(at + i, added[i]);
  return written(list, tail, *this);
}

Edit Workflow::insertBefore(int node, const QString &text) const {
  QVector<Piece> list = pieces(script_), added = newPieces(text);
  if (added.isEmpty())
    return failed(kNoCommand);
  const int at = nodes_[node].statement;
  /* the name of a zone and what else stands above stays above; the comment of the step stays with it */
  added.first().head.prepend(list[at].head);
  list[at].head.clear();
  for (int i = 0; i < added.size(); i++)
    list.insert(at + i, added[i]);
  return written(list, script_.tail, *this);
}

Edit Workflow::removeStep(int node) const {
  QVector<Piece> list = pieces(script_);
  const int at = nodes_[node].statement;
  const Piece gone = list.takeAt(at);
  QString tail = script_.tail;
  QString &next = at < list.size() ? list[at].head : tail;
  next.prepend(gone.head + gone.own);
  if (at > 0 && !list[at - 1].end.contains('\n') && gone.end.contains('\n'))
    list[at - 1].end = "\n";
  return written(list, tail, *this);
}

Edit Workflow::replaceStep(int node, const QString &text) const {
  QVector<Piece> list = pieces(script_), added = newPieces(text);
  if (added.isEmpty())
    return failed(QString(kNoCommand) + " To take the step away, delete it.");
  const int at = nodes_[node].statement;
  const Piece old = list.takeAt(at);
  added.first().head.prepend(old.head + old.own);
  Piece &last = added.last();
  if (last.note.trimmed().isEmpty())
    last.note = old.note;
  if (last.end == "\n")
    last.end = old.end;
  if (old.off)
    for (Piece &p : added)
      p.off = parseScript(p.text).statements.value(0).kind != StatementKind::Assignment;
  /* the first node made from it takes its place */
  for (Piece &p : added)
    if (parseScript(p.text).statements.value(0).kind != StatementKind::Assignment) {
      p.statement = at;
      break;
    }
  for (int i = 0; i < added.size(); i++)
    list.insert(at + i, added[i]);
  return written(list, script_.tail, *this);
}

Edit Workflow::switchSteps(const QVector<int> &nodes, bool on) const {
  QVector<Piece> list = pieces(script_);
  for (int i : nodes)
    list[nodes_[i].statement].off = !on;
  return written(list, script_.tail, *this);
}

Edit Workflow::moveStep(int node, int to) const {
  if (to < 0 || to >= nodes_.size() || to == node)
    return failed(to < node ? "The step is the first one already." : "The step is the last one already.");
  const int a = nodes_[node].statement, b = nodes_[to].statement;
  /* a setting must not change sides if the step uses or sets it */
  for (int i = qMin(a, b); i <= qMax(a, b); i++) {
    const Statement &s = script_.statements[i];
    if (s.kind != StatementKind::Assignment)
      continue;
    const QString name = s.text.section('=', 0, 0);
    if (script_.statements[a].text.contains(QRegularExpression("\\$\\{?[#!]?" + name + "\\b")))
      return failed(QString("Not moved: %1 uses the setting %2, which would then be %3.")
                        .arg(nameOf(*this, node), name, b < a ? "set only after it" : "changed before it"));
  }
  QVector<Piece> list = pieces(script_);
  QVector<Piece> moved = list;
  moved.move(a, b);
  for (int i = 0; i < list.size(); i++) {
    moved[i].changed = moved[i].statement != i;
    moved[i].head = list[i].head;
    moved[i].end = list[i].end;
  }
  /* The step joins the zone where it goes, and the others stay in theirs: the text with the line
   * of a zone keeps its place before the step that followed it. */
  auto startsZone = [](const QString &head) {
    const QStringList lines = head.split('\n');
    return std::any_of(lines.begin(), lines.end(), [](const QString &l) { return !zoneName(l).isEmpty() || l.trimmed() == kZoneEnd; });
  };
  QString tail = script_.tail;
  auto shift = [&](int from, int by) {
    QString head = moved[from].head;
    if (!startsZone(head))
      return;
    moved[from].head.clear();
    const int next = from + by;
    if (by < 0) {
      moved[next].head += head;
      return;
    }
    if (!moved[from].end.contains('\n') && !head.startsWith('\n'))
      head.prepend('\n');
    (next < moved.size() ? moved[next].head : tail).prepend(head);
  };
  if (b < a)
    for (int i = a; i > b; i--)
      shift(i, 1);
  else
    for (int i = a + 1; i <= b; i++)
      shift(i, -1);
  return written(moved, tail, *this);
}

Edit Workflow::connectAt(int from, int from_pin, int to, int rule, OptionStyle style) const {
  const Pin &out = nodes_[from].outputs[from_pin];
  const Node &n = nodes_[to];
  const QJsonValue input = n.description->described["inputs"].toArray()[rule];
  const QString key = inputKey(input);
  for (const Wire &w : wires_)
    if (w.from == from && w.from_pin == from_pin && w.to == to && w.to_pin >= 0 &&
        (n.inputs[w.to_pin].rule == rule || n.inputs[w.to_pin].listed))
      return failed("These two are connected already.");

  if (out.type != "swath" && out.file.contains('*'))
    return failed(QString("Not connected: the name of the file, %1, is known only after the step has run. Set it in the options of %2 then.")
                      .arg(out.file, nameOf(*this, to)));

  QStringList values;
  if (input["content"].toString() == "suffix") {
    if (out.file.startsWith('*'))
      values << out.file.mid(1);
  }
  else if (out.type == "swath" && !out.written.isEmpty())
    values << out.written << out.file;
  else if (out.type == "swath") { // several files: through a datalist that has them
    for (int i = to - 1; i >= 0; i--)
      for (const Pin &p : nodes_[i].outputs)
        if (p.type == "datalist" && p.content == out.file)
          values << p.written << p.file;
    if (values.isEmpty())
      return failed(QString("%1 needs a datalist of %2. Add a step that lists these files first, e.g. mbm_makedatalist.")
                        .arg(n.command, out.file));
  }
  else
    values << out.written << out.file;

  for (const QString &value : values) {
    if (value.isEmpty())
      continue;
    QVector<Argument> arguments = n.arguments;
    const int at = argumentIndex(n, key);
    if (at >= 0) {
      arguments[at].value = readWord(quotedWord(valueStart(key) + value));
      if (arguments[at].form == Argument::Flag)
        arguments[at].form = Argument::Attached;
    }
    else if (key.startsWith('#')) {
      Argument a;
      a.value = readWord(quotedWord(value));
      addArgument(&arguments, a);
    }
    else if (const Option *o = n.description->option(key.section('[', 0, 0)))
      addArgument(&arguments, newArgument(*o, valueStart(key) + value, style));
    const Edit e = withArguments(to, arguments);
    if (!e.ok())
      return e;
    const Workflow w = fromText(e.text, *catalog_);
    for (const Wire &x : w.wires_)
      if (!x.isOrder() && x.from == from && x.to == to && x.from_pin == from_pin)
        return e;
  }
  return failed(QString("Not connected: %1 would not find %2 there.").arg(nameOf(*this, to), out.file));
}

Edit Workflow::connect(int from, int from_pin, int to, int to_pin, OptionStyle style) const {
  if (from == to)
    return failed("A step cannot read its own output.");
  const Node &a = nodes_[from], &b = nodes_[to];
  if (b.kind != NodeKind::Described || a.kind != NodeKind::Described)
    return failed(QString("The files of %1 are not described yet. Set them in its options.")
                      .arg(b.kind != NodeKind::Described ? b.title : a.title));
  const QJsonArray inputs = b.description->described["inputs"].toArray();
  /* the pins: as given, else the first pair that fits, main ones first */
  int rule = to_pin >= 0 ? b.inputs[to_pin].rule : -1;
  if (to_pin >= 0 && rule < 0)
    return failed("These files are read through the datalist. Connect the datalist instead.");
  for (int pass = 0; pass < 2 && (from_pin < 0 || rule < 0); pass++)
    for (int o = 0; o < a.outputs.size() && (from_pin < 0 || rule < 0); o++) {
      if ((from_pin >= 0 && o != from_pin) || (from_pin < 0 && pass == 0 && !a.outputs[o].main))
        continue;
      for (int i = 0; i < inputs.size(); i++)
        if ((rule < 0 || rule == i) && accepts(inputs[i]["type"].toString(), a.outputs[o].type) &&
            (pass == 1 || inputs[i]["main"].toBool(true))) {
          from_pin = o;
          rule = i;
          break;
        }
    }
  if (from_pin < 0 || rule < 0 || !accepts(inputs[rule]["type"].toString(), a.outputs[from_pin].type))
    return failed(from_pin < 0 ? QString("%1 cannot read what %2 writes.").arg(b.title, a.title)
                               : QString("%1 cannot read a file of this kind there: %2.").arg(b.title, a.outputs[from_pin].file));
  if (from < to)
    return connectAt(from, from_pin, to, rule, style);
  /* the step that reads has to run later */
  for (const Wire &w : wires_)
    if (!w.isOrder() && w.from == to && w.to <= from)
      return failed(QString("%1 runs before %2, and %3 needs its files. Move the steps first.")
                        .arg(nameOf(*this, to), nameOf(*this, from), nameOf(*this, w.to)));
  const Edit moved = moveStep(to, from);
  if (!moved.ok())
    return moved;
  const Workflow w = fromText(moved.text, *catalog_);
  if (w.nodes_[from - 1].outputs.size() <= from_pin)
    return failed("Not connected: the files change when the step is moved.");
  return joinEdits(moved, w.connectAt(from - 1, from_pin, from, rule, style));
}

Edit Workflow::disconnect(const Wire &wire) const {
  if (wire.isOrder())
    return failed("This line shows the running order. Move a step to change it.");
  const Node &n = nodes_[wire.to];
  const Pin &pin = n.inputs[wire.to_pin];
  if (pin.listed)
    return failed("These files are read through the datalist. Disconnect the datalist instead.");
  if (pin.is_default)
    return failed(QString("%1 reads %2 by itself if no other file is set. Connect another file instead.").arg(n.command, pin.file));
  const QString key = inputKey(n.description->described["inputs"].toArray()[pin.rule]);
  QVector<Argument> arguments = n.arguments;
  if (key.startsWith('#'))
    removeArgument(&arguments, argumentIndex(n, key));
  else
    for (int i = arguments.size() - 1; i >= 0; i--)
      if (arguments[i].key == key.section('[', 0, 0) && arguments[i].value.value.startsWith(valueStart(key)))
        removeArgument(&arguments, i);
  return withArguments(wire.to, arguments);
}

QString Workflow::newStep(const QString &command, OptionStyle style) const {
  const Command *c = catalog_->command(command);
  if (!c)
    return command;
  QSet<QString> used;
  for (const Node &n : nodes_)
    for (const Pin &p : n.outputs)
      used << p.file;
  /* a name that the command takes by itself, for when an earlier step has it */
  static const QRegularExpression own("^\\{(output|O):([^}]+)\\}$");
  const QRegularExpressionMatch by_itself = own.match(c->described["outputs"].toArray().first()["file"].toString());
  QString text;
  for (int number = 1; number < 1000; number++) {
    QVector<Argument> arguments;
    auto numbered = [number](QString value) {
      const int dot = value.lastIndexOf('.');
      return value.insert(dot < 0 ? int(value.size()) : dot, QString("_%1").arg(number));
    };
    for (const QJsonValue &v : c->described["new"].toArray()) {
      const Option *o = c->option(v["option"].toString());
      if (!o)
        continue;
      QString value = v["value"].toString();
      if (number > 1 && o->long_name == "output")
        value = numbered(value);
      addArgument(&arguments, newArgument(*o, value, style));
    }
    if (number > 1 && by_itself.hasMatch())
      if (const Option *o = c->option(by_itself.captured(1)))
        addArgument(&arguments, newArgument(*o, numbered(by_itself.captured(2)), style));
    const QString previous = text;
    text = commandText(command, arguments);
    if (c->described["new_output"].isString()) // for the commands that print their result
      text += " > " + (number > 1 ? numbered(c->described["new_output"].toString()) : c->described["new_output"].toString());
    if (text == previous) // no name to change
      break;
    bool free = true;
    const Workflow w = fromText(text, *catalog_);
    for (const Node &n : w.nodes_)
      for (const Pin &p : n.outputs)
        free = free && (!p.main || !used.contains(p.file));
    if (free)
      break;
  }
  return text;
}

} // namespace hub
