/*--------------------------------------------------------------------
 *    The MB-system:  hub_history.cc  26/12/2026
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

#include "hub_files.h"
#include "hub_history.h"

#include <algorithm>
#include <numeric>

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QSysInfo>

namespace hub {

namespace {

constexpr qint64 kTolerance = 50;             // ms: clocks of file systems are coarse
const char *const kDifference = "difference"; // in place of a program
constexpr qsizetype kMostRuns = 20;           // of one command that are remembered
constexpr qint64 kMostOutput = 5 * 1000 * 1000; // letters of one step in the record

const char *stateName(NodeState s) {
  static const char *names[] = {"not run", "waiting", "running", "done", "check", "failed", "stopped", "out of date"};
  return names[int(s)];
}

QString longTime(qint64 ms) {
  const qint64 s = ms / 1000;
  return s < 60 ? QString::number(double(ms) / 1000, 'f', 1) + " s" : s < 3600 ? QString("%1 min %2 s").arg(s / 60).arg(s % 60) : QString("%1 h %2 min").arg(s / 3600).arg(s / 60 % 60);
}

} // namespace

QString processedFile(const QString &file) {
  static const QHash<QString, QString> formats = {{".all", ".mb58"}, {".kmall", ".mb261"}, {".s7k", ".mb89"}};
  const qsizetype dot = file.lastIndexOf('.');
  if (dot <= file.lastIndexOf('/'))
    return {};
  const QString suffix = file.mid(dot);
  return file.left(dot) + "p" + formats.value(suffix.toLower(), suffix);
}

namespace {

void listSwath(const QString &file, bool processed, int depth, QStringList *found) {
  QFile f(file);
  if (depth > 20 || !f.open(QIODevice::ReadOnly))
    return;
  f.close();
  for (const ListEntry &e : readDatalist(file)) {
    if (found->size() >= 100000)
      return;
    const bool p = e.use == ListEntry::Use::Processed || (e.use == ListEntry::Use::Unset && processed);
    if (e.is_list)
      listSwath(e.path, p, depth + 1, found);
    else {
      const QString done = p ? processedFile(e.path) : QString();
      *found << (!done.isEmpty() && QFileInfo::exists(done) ? done : e.path);
    }
  }
}

bool isRealName(const QString &file) {
  return !file.isEmpty() && !file.startsWith('-') && !file.contains("files in ") && !file.contains(QRegularExpression("[$`{*?\\n]"));
}

/* the words of a command that may be files */
QSet<QString> wordsOf(const QString &key) {
  static const QRegularExpression between("[\\s'\"`;()<>|=&]+");
  const QStringList l = key.split(between, Qt::SkipEmptyParts);
  return QSet<QString>(l.begin(), l.end());
}

} // namespace

QString recordFolder(const QString &folder) { return folder + "/mbhub_runs"; }

QString earlierGrid(const QString &grid, const QString &folder) {
  const QString inside = QDir(folder).relativeFilePath(grid);
  return recordFolder(folder) + "/before/" +
         (inside.startsWith("../") ? QString::fromLatin1(QCryptographicHash::hash(grid.toUtf8(), QCryptographicHash::Md5).toHex().left(8)) + '_' + QFileInfo(grid).fileName() : inside);
}

QStringList swathFiles(const QString &file, bool processed) {
  if (!file.endsWith(".mb-1"))
    return {file};
  QStringList found;
  listSwath(file, processed, 0, &found);
  return found;
}

int filesNotRead(const QString &datalist, int *files) {
  *files = 0;
  bool blanks = false;
  for (const QString &f : swathFiles(datalist))
    if (const QFileInfo i(f); i.isFile() && i.size() > 0) {
      ++*files;
      blanks = blanks || QDir(QFileInfo(datalist).path()).relativeFilePath(f).contains(' ');
    }
  const QString program = blanks ? QStandardPaths::findExecutable("mbdatalist") : QString();
  if (program.isEmpty())
    return 0;
  QProcess p;
  p.setWorkingDirectory(QFileInfo(datalist).path());
  p.setProcessChannelMode(QProcess::SeparateChannels);
  p.start(program, {"-I", QFileInfo(datalist).fileName()}, QIODevice::ReadOnly);
  if (!p.waitForFinished(10000) || p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
    p.kill();
    p.waitForFinished(1000);
    return 0;
  }
  return qMax(0, *files - int(p.readAllStandardOutput().count('\n')));
}

QString notReadText(const QString &datalist) {
  int files = 0;
  const int missed = filesNotRead(datalist, &files);
  if (missed == 0)
    return {};
  QStringList names;
  for (const QString &f : swathFiles(datalist))
    if (QFileInfo(f).size() > 0 && QDir(QFileInfo(datalist).path()).relativeFilePath(f).contains(' '))
      names << QFileInfo(f).fileName();
  const int more = missed - 3;
  return QString("left out %1 of %2 files (%3%4): this version of MB-System does not read files with a blank in their path from a datalist")
      .arg(missed).arg(files).arg(names.mid(0, qMin(missed, 3)).join(", "), more > 0 ? QString(" and %1 more").arg(more) : QString());
}

bool readsBlanks() {
  const QFileInfo program(QStandardPaths::findExecutable("mbdatalist"));
  if (!program.exists())
    return true;
  static QString asked;
  static bool reads = true;
  const QString now = program.canonicalFilePath() + QString::number(program.lastModified().toMSecsSinceEpoch());
  if (now == asked)
    return reads;
  QTemporaryDir dir;
  QDir(dir.path()).mkdir("a b");
  for (const QPair<QString, QByteArray> &f : {qMakePair(QString("a b/x.mb59"), QByteArray("x")), qMakePair(QString("datalist.mb-1"), QByteArray("a b/x.mb59 59\n"))})
    if (QFile file(dir.filePath(f.first)); !file.open(QIODevice::WriteOnly) || file.write(f.second) != f.second.size())
      return true;
  int files = 0;
  asked = now;
  reads = filesNotRead(dir.filePath("datalist.mb-1"), &files) == 0;
  return reads;
}

/*--------------------------------------------------------------------*/

QStringList resultNames(const Workflow &workflow, int node, bool *sure) {
  const Node &n = workflow.nodes()[node];
  QStringList names;
  for (const Pin &p : n.outputs)
    if (p.main && !p.file.isEmpty())
      names << p.file;
  *sure = true;
  if (n.kind != NodeKind::Described) {
    static const QRegularExpression between("[\\s'\"`;()<>|=&]+"), kinds("\\.(grd|nc|tiff?|ps|eps|pdf|png|jpe?g)$", QRegularExpression::CaseInsensitiveOption);
    for (const QString &w : workflow.script().statements[n.statement].text.split(between, Qt::SkipEmptyParts))
      if (w.contains(kinds) && !names.contains(w)) {
        names << w;
        *sure = false;
      }
  }
  return names;
}

void History::open(const QString &folder) {
  close();
  folder_ = folder;
  QFile f(recordFolder(folder) + "/steps.json");
  if (!f.open(QIODevice::ReadOnly))
    return;
  for (const QJsonValue &v : QJsonDocument::fromJson(f.readAll()).object()["steps"].toArray()) {
    Run r;
    for (const QJsonValue &t : v["times"].toArray())
      r.times << qMakePair(qint64(t[0].toDouble()), qint64(t[1].toDouble()));
    const QString state = v["state"].toString();
    for (NodeState s : {NodeState::Done, NodeState::Warning, NodeState::Failed, NodeState::Stopped})
      if (state == stateName(s))
        r.result.state = s;
    r.result.exit_code = v["exit"].toInt();
    r.result.milliseconds = qint64(v["ms"].toDouble());
    r.result.message = v["message"].toString();
    r.program = v["program"].toString();
    for (const QJsonValue &w : v["writes"].toArray())
      r.writes << w.toString();
    for (const QJsonValue &w : v[v["results"].isArray() ? "results" : "writes"].toArray())
      r.results << w.toString();
    if (!r.times.isEmpty() && r.result.state != NodeState::None)
      runs_[v["command"].toString()] = r;
  }
}

/* the command of each step with the values of the settings; the second one with the same text gets a number */
QStringList History::keys(const Workflow &workflow) {
  static const QRegularExpression use("\\$(?:([A-Za-z_]\\w*)|\\{([A-Za-z_]\\w*)\\})");
  QHash<QString, QString> settings;
  auto filled = [&settings](const QString &text) {
    QString t;
    qsizetype from = 0;
    for (auto it = use.globalMatch(text); it.hasNext();) {
      const QRegularExpressionMatch m = it.next();
      const QString name = m.captured(1) + m.captured(2);
      t += QStringView(text).mid(from, m.capturedStart() - from);
      t += settings.contains(name) ? settings[name] : m.captured();
      from = m.capturedEnd();
    }
    return t + text.mid(from);
  };
  QStringList list;
  QHash<QString, int> often;
  for (const Statement &s : workflow.script().statements) {
    if (s.kind == StatementKind::Assignment) {
      const Word w = s.words.first();
      settings[w.value.section('=', 0, 0)] = filled(w.value.section('=', 1));
      continue;
    }
    QString key = filled(s.text);
    if (s.kind == StatementKind::Command)
      key = key.replace("\\\n", " ").simplified();
    if (s.off) {
      list << QString();
      continue;
    }
    const int number = ++often[key];
    list << (number == 1 ? key : key + "\n#" + QString::number(number));
  }
  return list;
}

bool History::add(const Workflow &workflow, int node, const QDateTime &start, const NodeResult &result, QString *error) {
  Run &r = runs_[keys(workflow)[node]];
  r.times << qMakePair(start.toMSecsSinceEpoch(), QDateTime::currentMSecsSinceEpoch());
  if (r.times.size() > kMostRuns)
    r.times.removeFirst();
  r.result = result;
  r.program = workflow.nodes()[node].command;
  r.writes.clear();
  for (const Pin &p : workflow.nodes()[node].outputs)
    if (!p.file.isEmpty())
      r.writes << p.file;
  bool sure;
  r.results = resultNames(workflow, node, &sure);
  return save(error);
}

bool History::addDifference(const QString &file, const QString &made, QString *error) {
  Run r;
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  r.times << qMakePair(now, now);
  r.result.state = NodeState::Done;
  r.program = kDifference;
  r.results << file;
  r.result.message = made;
  runs_[QString("# difference ") + file] = r; // no command has such a text
  return save(error);
}

QVector<EarlierResult> History::results() const {
  QVector<const QString *> keys;
  for (auto it = runs_.constBegin(); it != runs_.constEnd(); ++it)
    keys << &it.key();
  auto ended = [this](const QString *k) { return runs_.constFind(*k)->times.last().second; };
  std::sort(keys.begin(), keys.end(), [&](const QString *a, const QString *b) { return ended(a) != ended(b) ? ended(a) > ended(b) : *a < *b; });
  QVector<EarlierResult> list;
  QSet<QString> seen;
  for (const QString *k : keys) {
    const Run &r = *runs_.constFind(*k);
    const bool difference = r.program == kDifference;
    for (const QString &name : r.results) {
      if (name.isEmpty() || !isRealName(name))
        continue;
      const QString file = QDir::cleanPath(QDir(folder_).absoluteFilePath(name.startsWith("~/") ? QDir::homePath() + name.mid(1) : name));
      if (seen.contains(file) || file.startsWith(recordFolder(folder_) + '/') || !QFileInfo(file).isFile())
        continue;
      seen << file;
      list << EarlierResult{file, difference ? r.result.message : k->section("\n#", 0, 0), difference};
    }
  }
  return list;
}

bool History::save(QString *error) const {
  QJsonArray steps;
  for (auto it = runs_.constBegin(); it != runs_.constEnd(); ++it) {
    QJsonArray times;
    for (const auto &t : it->times)
      times << QJsonArray{double(t.first), double(t.second)};
    steps << QJsonObject{{"command", it.key()},          {"times", times},       {"state", stateName(it->result.state)},
                         {"exit", it->result.exit_code}, {"ms", double(it->result.milliseconds)}, {"message", it->result.message},
                         {"program", it->program},        {"writes", QJsonArray::fromStringList(it->writes)},
                         {"results", QJsonArray::fromStringList(it->results)}};
  }
  QDir().mkpath(recordFolder(folder_));
  QSaveFile f(recordFolder(folder_) + "/steps.json");
  const QByteArray json = QJsonDocument(QJsonObject{{"mbhub-steps", 1}, {"steps", steps}}).toJson(QJsonDocument::Compact);
  if (f.open(QIODevice::WriteOnly) && f.write(json) == json.size() && f.commit())
    return true;
  *error = f.fileName() + ": " + f.errorString();
  return false;
}

/* why a file that the step reads makes it out of date; empty if none does */
QString History::staleFile(const Workflow &workflow, int node, const QString &key, const QVector<const Run *> &runs,
                           QHash<QString, qint64> *seen) const {
  const Node &n = workflow.nodes()[node];
  const qint64 start = runs[node]->times.last().first;
  const QDir dir(folder_);
  auto changed = [&](const QString &path) {
    auto it = seen->constFind(path);
    if (it == seen->constEnd()) {
      const QFileInfo info(path);
      it = seen->insert(path, info.exists() && !info.isDir() ? info.lastModified().toMSecsSinceEpoch() : -1);
    }
    const qint64 time = *it;
    if (time <= start)
      return false;
    /* written by this step or a later one: that is how the script works */
    for (int k = node; k < runs.size(); k++)
      if (runs[k])
        for (const auto &t : runs[k]->times)
          if (time >= t.first - kTolerance && time <= t.second + kTolerance)
            return false;
    return true;
  };
  auto why = [&dir](const QString &path) { return dir.relativeFilePath(path) + " is newer"; };
  if (n.kind != NodeKind::Described) {
    QStringList words = wordsOf(key).values();
    std::sort(words.begin(), words.end());
    for (const QString &w : words)
      if (w.contains('.') && isRealName(w) && changed(dir.filePath(w)))
        return why(dir.filePath(w));
    return {};
  }
  const QJsonArray rules = n.description->described["inputs"].toArray();
  /* a file that the step also writes, such as the .par files of mbset: others may add to it without making this step out of date */
  QSet<QString> own;
  for (const Pin &p : n.outputs)
    own << (p.file.contains(" of ") ? p.file.section(" of ", 0, 0) : p.file);
  auto writes = [&own](const QString &suffix) { return std::any_of(own.begin(), own.end(), [&suffix](const QString &f) { return f.endsWith(suffix); }); };
  for (const Pin &p : n.inputs) {
    if (p.listed || p.rule < 0 || own.contains(p.file))
      continue;
    const QJsonValue rule = rules[p.rule];
    if (rule["content"].toString() == "suffix") { // makes a list: new files count, not newer ones
      for (const Pin &out : n.outputs) {
        if (out.type != "datalist" || !isRealName(out.file) || !p.file.startsWith('*') || !QFileInfo::exists(dir.filePath(out.file)))
          continue;
        const QString folder = QFileInfo(dir.filePath(out.file)).path();
        const QStringList there = QDir(folder).entryList({p.file}, QDir::Files);
        QSet<QString> known, results;
        for (const QString &f : swathFiles(dir.filePath(out.file)))
          known << QFileInfo(f).fileName();
        for (const QString &f : there)
          results << processedFile(f);
        for (const QString &f : there)
          if (!known.contains(f) && !results.contains(f))
            return f + " is not in " + out.file;
      }
      continue;
    }
    if (!isRealName(p.file))
      continue;
    const QString path = dir.filePath(p.file.startsWith("~/") ? QDir::homePath() + p.file.mid(1) : p.file);
    if (changed(path))
      return why(path);
    if (!rule["reads_listed_files"].toBool())
      continue;
    for (const QString &f : swathFiles(path)) {
      if (changed(f))
        return why(f);
      for (const QJsonValue &suffix : rule["beside"].toArray())
        if (!writes(suffix.toString()) && changed(f + suffix.toString()))
          return why(f + suffix.toString());
    }
  }
  for (const Pin &p : n.outputs)
    if (p.certain && isRealName(p.file) && !QFileInfo::exists(dir.filePath(p.file))) {
      bool removed = false; // by the script itself
      for (int k = node + 1; k < workflow.nodes().size(); k++)
        removed = removed || QStringList{"rm", "mv"}.contains(workflow.nodes()[k].command) || workflow.nodes()[k].kind == NodeKind::Shell;
      if (!removed)
        return p.file + " is not there any more";
    }
  return {};
}

QVector<NodeResult> History::judge(const Workflow &workflow, const QStringList &without) const {
  const int size = int(workflow.nodes().size());
  QVector<NodeResult> judged(size);
  if (!isOpen())
    return judged;
  const QStringList key = keys(workflow);
  QVector<const Run *> runs(size, nullptr);
  for (int i = 0; i < size; i++) {
    const auto it = runs_.constFind(key[i]);
    if (!workflow.nodes()[i].off && it != runs_.constEnd())
      runs[i] = &*it;
  }
  /* the steps before that a step depends on: they write what it reads, or the same file */
  QHash<QString, QVector<int>> writers;
  QVector<int> origin(size); // where it started
  std::iota(origin.begin(), origin.end(), 0);
  QSet<int> changed;         // did not run as they are now, and a step after them did
  QVector<QVector<int>> wired(size);
  for (const Wire &w : workflow.wires())
    if (!w.isOrder())
      wired[w.to] << w.from;
  QHash<QString, qint64> seen;
  for (const QString &f : without)
    for (const char *beside : {".esf", ".par", ".inf", ".fbt", ".fnv"})
      seen[f + beside] = -1;
  const QSet<QString> in_script(key.begin(), key.end());
  for (int i = 0; i < size; i++) {
    const Node &n = workflow.nodes()[i];
    if (n.off)
      continue;
    QSet<int> before(wired[i].begin(), wired[i].end());
    for (const QVector<Pin> *pins : {&n.inputs, &n.outputs})
      for (const Pin &p : *pins)
        for (int j : writers.value(p.file))
          before << j;
    if (n.kind != NodeKind::Described)
      for (const QString &w : wordsOf(key[i]))
        for (int j : writers.value(w))
          before << j;
    for (const Pin &p : n.outputs)
      if (!p.file.isEmpty())
        writers[p.file] << i;
    if (!runs[i])
      continue;
    judged[i] = runs[i]->result;
    if (judged[i].state != NodeState::Done && judged[i].state != NodeState::Warning)
      continue;
    const QDateTime ran = QDateTime::fromMSecsSinceEpoch(runs[i]->times.last().first);
    if (judged[i].message.isEmpty())
      judged[i].message = "ran on " + ran.toString("d MMM yyyy, HH:mm:ss");
    if (n.description && n.description->window) // what was edited stays; it is opened again only if someone wants to
      continue;
    QString why;
    QList<int> sorted = before.values();
    std::sort(sorted.begin(), sorted.end());
    for (int j : sorted) {
      const Node &b = workflow.nodes()[j];
      if (b.description && b.description->window) // the files tell if something was saved
        continue;
      if (!runs[j])
        why = QString("step %1 was changed or has not run").arg(j + 1);
      else if (runs[j]->times.last().first > runs[i]->times.last().first)
        why = QString("step %1 ran again after it").arg(j + 1);
      else if (judged[j].state == NodeState::Outdated)
        why = QString("step %1 is out of date").arg(j + 1);
      else if (judged[j].state == NodeState::Failed || judged[j].state == NodeState::Stopped)
        why = QString("step %1 did not succeed").arg(j + 1);
      if (why.isEmpty())
        continue;
      if (!runs[j])
        changed << j;
      if (!runs[j] || judged[j].state != NodeState::Done) // else j is up to date, and it starts here
        judged[i].follows = judged[j].state != NodeState::Warning;
      if (judged[i].follows)
        origin[i] = origin[j];
      if (origin[i] != i && origin[i] != j)
        why += QString("; it started at step %1").arg(origin[i] + 1);
      break;
    }
    /* the same program with other options, which the script does not have (any more), wrote the same file */
    for (auto it = runs_.constBegin(); it != runs_.constEnd() && why.isEmpty(); ++it)
      if (it->program == n.command && it->times.last().first > runs[i]->times.last().first && !in_script.contains(it.key()))
        for (const Pin &p : n.outputs)
          if (why.isEmpty() && !p.file.isEmpty() && it->writes.contains(p.file))
            why = p.file + " was written again with other options";
    if (why.isEmpty())
      why = staleFile(workflow, i, key[i], runs, &seen);
    if (!why.isEmpty()) {
      judged[i].state = NodeState::Outdated;
      judged[i].message = "out of date: " + why;
    }
  }
  for (int j : changed) {
    judged[j].state = NodeState::Outdated;
    judged[j].message = "was changed or has not run";
  }
  return judged;
}

QVector<int> History::toRun(const Workflow &workflow, const QVector<NodeResult> &judged) {
  QVector<int> steps;
  for (int i = 0; i < judged.size(); i++)
    if (!workflow.nodes()[i].off && judged[i].state != NodeState::Done && judged[i].state != NodeState::Warning)
      steps << i;
  return steps;
}

/*--------------------------------------------------------------------*/

/* asked once for each place: "MB-System 5.8.3beta36 (/usr/local/bin)" */
static QString versionOf(const QString &program, const QStringList &arguments, const QRegularExpression &version, const QString &name) {
  static QHash<QString, QString> known;
  const QString path = QStandardPaths::findExecutable(program);
  if (path.isEmpty())
    return name + " not found";
  if (!known.contains(path)) {
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(path, arguments);
    if (!p.waitForFinished(3000)) {
      p.kill();
      p.waitForFinished(1000);
    }
    const QRegularExpressionMatch m = version.match(QString::fromUtf8(p.readAll()));
    known[path] = QString("%1 %2 (%3)").arg(name, m.hasMatch() ? m.captured(1) : QString("of unknown version"), QFileInfo(path).path());
  }
  return known[path];
}

QString RunRecord::number(int node) const {
  const int place = places_.value(node, node);
  return place < 0 ? QString("added") : QString::number(place + 1);
}

bool RunRecord::begin(const Workflow &workflow, const QVector<int> &steps, const QString &folder, const QString &script, QString *error, const QVector<int> &places) {
  places_ = places;
  summary_.clear();
  line_.clear();
  file_.reset();
  path_.clear();
  const QDateTime now = QDateTime::currentDateTime();
  const QString name = script.isEmpty() ? QString("new_script") : QFileInfo(script).completeBaseName();
  QDir().mkpath(recordFolder(folder));
  auto f = std::make_unique<QFile>();
  for (int k = 1; k < 100; k++) { // never over another one
    f->setFileName(QString("%1/%2_%3%4.txt").arg(recordFolder(folder), now.toString("yyyyMMdd_HHmmss"), name, k > 1 ? "_" + QString::number(k) : QString()));
    if (f->open(QIODevice::WriteOnly | QIODevice::NewOnly) || !f->exists())
      break;
  }
  if (!f->isOpen()) {
    *error = f->fileName() + ": " + f->errorString();
    return false;
  }
  file_ = std::move(f);
  path_ = file_->fileName();
  static const QRegularExpression mb("[Vv]ersion (\\d\\S*)"), gmt("(\\d+\\.\\d+\\S*)");
  QStringList list;
  for (int i : steps)
    list << number(i);
  const bool all = places.isEmpty() && steps.size() == workflow.nodes().size();
  write(QString("MB-System Central Hub: record of a run\n\nStarted:   %1\nScript:    %2\nFolder:    %3\nPrograms:  %4\n           %5\nComputer:  %6, %7\nSteps:     %8\n")
            .arg(now.toString("yyyy-MM-dd HH:mm:ss t"), script.isEmpty() ? QString("not saved") : script, folder,
                 versionOf("mbinfo", {"-H"}, mb, "MB-System"), versionOf("gmt", {"--version"}, gmt, "GMT"), QSysInfo::machineHostName(),
                 QSysInfo::prettyProductName(), all ? QString("all %1").arg(steps.size()) : list.join(", ")));
  if (!workflow.settings().isEmpty())
    write("Settings:\n");
  for (const Setting &s : workflow.settings())
    write("           " + s.name + " = " + s.value + "\n");
  return true;
}

void RunRecord::write(const QString &text) {
  if (file_)
    file_->write(text.toUtf8());
}

void RunRecord::startStep(const Workflow &workflow, int node) {
  const Node &n = workflow.nodes()[node];
  write(QString("\n----- Step %1, %2, %3\n%4\n\n").arg(number(node)).arg(n.title, QTime::currentTime().toString("HH:mm:ss"), workflow.script().statements[n.statement].text));
  written_ = 0;
  cut_ = false;
  if (file_)
    file_->flush();
}

/* a progress display (\r) leaves only its last state */
void RunRecord::output(const QString &text) {
  if (!file_)
    return;
  line_ += text;
  qsizetype from = 0;
  QString lines;
  for (qsizetype at; (at = line_.indexOf('\n', from)) >= 0; from = at + 1) {
    const QStringView line = QStringView(line_).mid(from, at - from);
    lines += line.mid(line.lastIndexOf('\r') + 1);
    lines += '\n';
  }
  line_.remove(0, from);
  if (line_.size() > 4000) {
    const qsizetype last = line_.lastIndexOf('\r') + 1;
    if (last > 0)
      line_.remove(0, last);
    else {
      lines += line_ + '\n';
      line_.clear();
    }
  }
  if (written_ + lines.size() > kMostOutput) {
    if (!cut_)
      write("[more output of this step is left out]\n");
    cut_ = true;
  }
  else if (!lines.isEmpty()) {
    write(lines);
    written_ += lines.size();
  }
}

void RunRecord::note(const QString &text) { write(text + "\n"); }

void RunRecord::endStep(const Workflow &workflow, int node, const NodeResult &r) {
  if (!line_.isEmpty())
    output("\n");
  const QString end = QString("%1, %2%3").arg(stateName(r.state), longTime(r.milliseconds), r.message.isEmpty() ? QString() : ": " + r.message);
  write(QString("----- Step %1 %2\n").arg(number(node)).arg(end));
  const Node &n = workflow.nodes()[node];
  summary_ << QString("%1  %2  %3").arg(number(node), 5).arg((n.kind == NodeKind::Shell ? QString("bash") : n.command).leftJustified(20), end);
}

void RunRecord::end(const Workflow &workflow, const QString &how) {
  if (!file_)
    return;
  write(QString("\n===== Summary\n%1\n\nEnded:     %2\n%3\n\n===== The script\n%4").arg(summary_.join('\n'), QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss t"), how, workflow.text()));
  file_.reset();
}

/*--------------------------------------------------------------------*/

QVector<LockFile> findLocks(const QString &folder, const QStringList &swath_files) {
  QVector<LockFile> locks;
  QSet<QString> seen;
  auto look = [&](const QString &path, bool sure) {
    QFile f(path);
    if (seen.contains(path) || !f.exists())
      return;
    LockFile lock;
    lock.path = path;
    if (f.open(QIODevice::ReadOnly))
      for (const QByteArray &line : f.read(100000).split('\n')) {
        const QString t = QString::fromUtf8(line).trimmed();
        for (const auto &[start, field] : {std::pair("Locking Program: ", &lock.program), std::pair("Locking User: ", &lock.user),
                                           std::pair("Locking CPU: ", &lock.computer), std::pair("Locking Time: ", &lock.date)})
          if (t.startsWith(start))
            *field = t.mid(int(qstrlen(start)));
      }
    if (sure || !lock.program.isEmpty()) {
      seen << path;
      locks << lock;
    }
  };
  for (const QString &file : swath_files)
    look(QDir::cleanPath(file) + ".lck", true);
  QStringList folders = {folder};
  const QStringList inside = QDir(folder).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
  for (const QString &d : inside.mid(0, 1000))
    folders << folder + '/' + d;
  for (const QString &d : folders)
    for (const QString &name : QDir(d).entryList({"*.lck"}, QDir::Files))
      look(QDir::cleanPath(d + '/' + name), false);
  if (!locks.isEmpty()) {
    QProcess ps;
#ifdef Q_OS_WIN
    ps.start("tasklist", {"/fo", "csv", "/nh"}); // "mbprocess.exe","4711",...
#else
    ps.start("ps", {"-A", "-o", "comm="});
#endif
    ps.waitForFinished(3000);
    QSet<QString> names;
    for (const QByteArray &line : ps.readAllStandardOutput().split('\n'))
#ifdef Q_OS_WIN
      names << QString::fromUtf8(line).section('"', 1, 1).toLower();
#else
      names << QFileInfo(QString::fromUtf8(line).trimmed()).fileName().toLower();
#endif
    for (LockFile &l : locks) // Linux gives 15 letters; mbeditviz-qt may call itself mbeditviz
      for (const QString &name : names)
        l.running = l.running || (!name.isEmpty() && !l.program.isEmpty() && name.startsWith(l.program.toLower().left(15)));
  }
  return locks;
}

QString describe(const LockFile &l) {
  if (l.program.isEmpty())
    return QFileInfo(l.path).fileName() + ": does not tell which program made it";
  return QString("%1: %2, by %3 on %4, %5%6").arg(QFileInfo(l.path).fileName(), l.program, l.user, l.computer, l.date, l.running ? " - a program of this name is running" : "");
}

} // namespace hub
