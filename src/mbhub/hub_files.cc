/*--------------------------------------------------------------------
 *    The MB-system:  hub_files.cc  27/12/2026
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

#include <algorithm>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTimeZone>

namespace hub {

namespace {

constexpr int kMostFiles = 200000;

/* the format that the ending .mbNN of a name gives; 0: another ending */
int formatOf(const QString &name) {
  static const QRegularExpression ending("\\.mb(-?\\d{1,3})$", QRegularExpression::CaseInsensitiveOption);
  const QRegularExpressionMatch m = ending.match(name);
  return m.hasMatch() ? m.captured(1).toInt() : 0;
}

/* The files of a folder, looked up once: much faster than one question for each file, above all
 * on a disk in the network. */
class Folders {
public:
  struct Entry {
    qint64 time = 0; // seconds, as mbprocess compares them
    bool empty = true;
  };
  const QHash<QString, Entry> &in(const QString &folder) {
    auto it = known_.find(folder);
    if (it == known_.end()) {
      it = known_.insert(folder, {});
      for (const QFileInfo &f : QDir(folder).entryInfoList(QDir::Files | QDir::Hidden))
        it->insert(f.fileName(), {f.lastModified().toSecsSinceEpoch(), f.size() == 0});
    }
    return *it;
  }
  /* nullptr: not there */
  const Entry *find(const QString &path) {
    const qsizetype slash = path.lastIndexOf('/');
    const QHash<QString, Entry> &files = in(path.left(qMax(qsizetype(1), slash)));
    const auto it = files.constFind(path.mid(slash + 1));
    return it == files.constEnd() ? nullptr : &*it;
  }

private:
  QHash<QString, QHash<QString, Entry>> known_;
};

/* the lines NAME value of a parameter file, names in capitals */
QHash<QString, QString> readParameters(const QString &path) {
  QHash<QString, QString> found;
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
    return found;
  for (const QByteArray &line : f.read(1000000).split('\n')) {
    const QString t = QString::fromUtf8(line).trimmed();
    if (t.isEmpty() || t.startsWith('#'))
      continue;
    const qsizetype blank = t.indexOf(QRegularExpression("\\s"));
    found[(blank < 0 ? t : t.left(blank)).toUpper()] = blank < 0 ? QString() : t.mid(blank).trimmed();
  }
  return found;
}

/* start and flagged beams, from the text that mbinfo writes */
void readStatistics(const QString &path, SurveyItem *item) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
    return;
  static const QRegularExpression flagged("Number of Flagged Beams:\\s*\\d+\\s+([\\d.]+)%"),
      start("Start of Data:\\s*\\n\\s*Time:\\s*(\\d+)\\s+(\\d+)\\s+(\\d+)\\s+(\\d+):(\\d+):(\\d+)");
  const QString t = QString::fromUtf8(f.read(20000));
  if (const QRegularExpressionMatch m = flagged.match(t); m.hasMatch())
    item->flagged = m.captured(1).toDouble();
  /* those of the first and the last ping; the smallest and largest depth are often bad beams */
  static const QRegularExpression depth("Lat:\\s*\\S+\\s+Depth:\\s*([\\d.]+) meters");
  double sum = 0;
  int depths = 0;
  for (auto i = depth.globalMatch(t); i.hasNext();)
    if (const double d = i.next().captured(1).toDouble(); d > 0) {
      sum += d;
      depths++;
    }
  if (depths > 0)
    item->depth = sum / depths;
  if (const QRegularExpressionMatch m = start.match(t); m.hasMatch())
    item->start = QDateTime(QDate(m.captured(3).toInt(), m.captured(1).toInt(), m.captured(2).toInt()),
                            QTime(m.captured(4).toInt(), m.captured(5).toInt(), m.captured(6).toInt()), QTimeZone::utc());
}

/* The same comparison as in mbprocess. */
void judge(SurveyItem *item, Folders *folders) {
  const QString &path = item->path, folder = path.left(path.lastIndexOf('/')), name = path.mid(path.lastIndexOf('/') + 1);
  const Folders::Entry *file = folders->find(path);
  if (!file || file->empty) {
    item->why = file ? "The file is empty." : "The file is not there.";
    return;
  }
  item->locked = folders->find(path + ".lck");
  readStatistics(path + ".inf", item);
  const Folders::Entry *parameters = folders->find(path + ".par"), *edits = folders->find(path + ".esf");
  if (!parameters) {
    if (edits) {
      item->state = FileState::Edited;
      item->why = "There are edits, but no parameter file (.par) yet.";
      return;
    }
    if (formatOf(name) > 0) {
      item->state = FileState::Unprocessed;
      item->why = "No edits and no parameter file (.par).";
      return;
    }
    static const QRegularExpression processed("^\\.mb\\d+$", QRegularExpression::CaseInsensitiveOption);
    const QString root = name.left(name.lastIndexOf('.'));
    item->state = FileState::Raw;
    item->why = "No preprocessed file beside it.";
    for (auto it = folders->in(folder).constBegin(); it != folders->in(folder).constEnd(); ++it)
      if (it.key().startsWith(root) && processed.match(it.key().mid(root.size())).hasMatch()) {
        item->state = FileState::Preprocessed;
        item->why = "Preprocessed as " + it.key() + ".";
        break;
      }
    return;
  }
  const QHash<QString, QString> p = readParameters(path + ".par");
  auto beside = [&folder](const QString &file) { return QDir::cleanPath(QDir(folder).filePath(file)); };
  const QString output = p.value("OUTFILE");
  const Folders::Entry *done = output.isEmpty() ? nullptr : folders->find(beside(output));
  if (!done) {
    const bool edited = edits && p.value("EDITSAVEMODE").toInt() != 0;
    item->state = edited || !output.isEmpty() ? FileState::Edited : FileState::Unprocessed;
    item->why = edited ? "Edited, not processed yet." : "Has parameters, but is not processed yet.";
    return;
  }
  item->state = FileState::Processed;
  item->why = "Processed as " + output + ".";
  QString newer;
  auto compare = [&](const Folders::Entry *e, const QString &what) {
    if (e && e->time > done->time && newer.isEmpty())
      newer = what;
  };
  if (p.value("EDITSAVEMODE").toInt() != 0)
    compare(folders->find(beside(p.value("EDITSAVEFILE"))), "The edits are");
  for (const auto &[key, what] : {std::pair("NAV", "The navigation is"), std::pair("NAVADJ", "The adjusted navigation is"), std::pair("ATTITUDE", "The attitude is"),
                                  std::pair("SENSORDEPTH", "The sensor depth is"), std::pair("SVP", "The sound velocity profile is")})
    if (p.value(QString(key) + "MODE").toInt() != 0 && !p.value(QString(key) + "FILE").isEmpty())
      compare(folders->find(beside(p.value(QString(key) + "FILE"))), what);
  compare(parameters, "The parameters are");
  compare(file, "The swath file is");
  if (!newer.isEmpty()) {
    item->state = FileState::Outdated;
    item->why = newer + " newer than " + output + ".";
  }
  readStatistics(beside(output) + ".inf", item);
}

struct Reader {
  const std::atomic<bool> *cancel;
  Folders folders;
  bool states = true;
  int files = 0;
  QStringList open; // the lists that are being read

  /* use, weight: from the lists above */
  void read(SurveyItem *list, int depth) {
    if (depth > 25) // as MBIO
      return;
    if (open.contains(list->path)) { // MBIO goes round until this depth
      list->state = FileState::Missing;
      list->why = "This datalist names itself.";
      return;
    }
    open << list->path;
    const QString folder = QFileInfo(list->path).path();
    const ListEntry::Use use = list->use;
    const double weight = list->weight;
    QHash<QString, int> places; // of the folders in list->items
    for (const ListEntry &e : readDatalist(list->path)) {
      if ((cancel && *cancel) || files >= kMostFiles)
        return;
      SurveyItem item;
      item.path = e.path;
      item.name = QDir(folder).relativeFilePath(e.path);
      item.format = e.format;
      item.use = use != ListEntry::Use::Unset ? use : e.use;
      item.weight = weight >= 0 && (e.weight < 0 || !e.local_weight) ? weight : e.weight;
      if (e.is_list) {
        item.kind = SurveyItem::Kind::List;
        if (e.there) {
          item.state = FileState::Processed; // a list has no state of its own
          read(&item, depth + 1);
        }
        else
          item.why = "The datalist is not there.";
        list->items << item;
        continue;
      }
      files++;
      if (states)
        judge(&item, &folders);
      else
        item.state = e.there ? FileState::Processed : FileState::Missing;
      const QString own = item.path.left(item.path.lastIndexOf('/'));
      if (own == folder) {
        list->items << item;
        continue;
      }
      if (!places.contains(own)) {
        SurveyItem f;
        f.kind = SurveyItem::Kind::Folder;
        f.path = own;
        f.name = QDir(folder).relativeFilePath(own);
        places[own] = int(list->items.size());
        list->items << f;
      }
      item.name = item.path.mid(own.size() + 1);
      list->items[places[own]].items << item;
    }
    open.removeLast();
  }
};

} // namespace

QVector<ListEntry> readDatalist(const QString &file) {
  QVector<ListEntry> entries;
  QFile f(file);
  if (!f.open(QIODevice::ReadOnly))
    return entries;
  const QDir folder = QFileInfo(file).absoluteDir();
  ListEntry::Use use = ListEntry::Use::Unset;
  bool local_weight = true;
  static const QRegularExpression blanks("\\s+");
  while (!f.atEnd() && entries.size() < kMostFiles) {
    QString line = QString::fromUtf8(f.readLine(10000)).trimmed();
    if (line.isEmpty() || line.startsWith('#'))
      continue;
    if (line.startsWith('$')) { // the first of the two counts
      if (use == ListEntry::Use::Unset && (line.startsWith("$PROCESSED") || line.startsWith("$RAW")))
        use = line.startsWith("$RAW") ? ListEntry::Use::Raw : ListEntry::Use::Processed;
      local_weight = local_weight && !line.startsWith("$NOLOCALWEIGHT");
      continue;
    }
    ListEntry e;
    e.use = use;
    e.local_weight = local_weight;
    if (line.startsWith("P:") || line.startsWith("R:") || line.startsWith("A:")) {
      e.use = line.startsWith("R:") ? ListEntry::Use::Raw : ListEntry::Use::Processed;
      line = line.mid(2).trimmed();
    }
    /* The name goes to the first blank if that gives a file. Otherwise it may have blanks: the
     * shortest longer one that is a file and is followed by nothing or by numbers. */
    auto values = [](const QString &rest, ListEntry *e) { // format and weight behind the name
      const QStringList l = rest.split(blanks, Qt::SkipEmptyParts);
      bool good = true;
      const int format = l.isEmpty() ? 0 : l[0].toInt(&good);
      if (!good)
        return -1;
      e->format = l.isEmpty() ? 0 : format;
      const double weight = l.size() > 1 ? l[1].toDouble(&good) : -1;
      e->weight = good ? weight : -1;
      return int(qMin(qsizetype(2), l.size()));
    };
    auto isFile = [&folder](const QString &name) {
      const QFileInfo i(folder.filePath(name));
      return i.isFile() && i.size() > 0;
    };
    QVector<qsizetype> ends;
    for (auto m = blanks.globalMatch(line); m.hasNext();)
      ends << m.next().capturedStart();
    ends << line.size();
    int named = -1; // the first name that is followed by a format, for a file that is not there
    for (int i = 0; i < ends.size() && !e.there; i++) {
      ListEntry with = e;
      const int n = values(line.mid(ends[i]), &with);
      if (i > 0 && n < 0)
        continue;
      const QString name = line.left(ends[i]);
      const bool there = isFile(name);
      if (there || i == 0 || (n > 0 && named <= 0)) {
        e = with;
        e.path = name;
        e.there = there;
        named = qMax(named, n > 0 ? 1 : 0);
      }
    }
    if (e.format == 0)
      e.format = formatOf(e.path);
    e.is_list = e.format == -1;
    e.path = QDir::cleanPath(folder.filePath(e.path));
    entries << e;
  }
  return entries;
}

QStringList lockedFiles(const SurveyItem &survey) {
  QStringList files;
  if (survey.kind == SurveyItem::Kind::File && survey.locked)
    files << survey.path;
  for (const SurveyItem &i : survey.items)
    files << lockedFiles(i);
  return files;
}

QString stateName(FileState state) {
  switch (state) {
  case FileState::Missing: return "missing";
  case FileState::Raw: return "raw";
  case FileState::Preprocessed: return "preprocessed";
  case FileState::Unprocessed: return "not processed";
  case FileState::Edited: return "to process";
  case FileState::Outdated: return "out of date";
  case FileState::Processed: return "processed";
  }
  return {};
}

SurveyItem readSurvey(const QString &datalist, const std::atomic<bool> *cancel, bool states) {
  SurveyItem survey;
  survey.kind = SurveyItem::Kind::List;
  survey.path = QDir::cleanPath(QFileInfo(datalist).absoluteFilePath());
  survey.name = QFileInfo(datalist).fileName();
  survey.format = -1;
  if (QFileInfo(survey.path).isFile())
    survey.state = FileState::Processed;
  else
    survey.why = "The datalist is not there.";
  Reader reader{cancel, {}, states};
  reader.read(&survey, 0);
  if (states)
    fillNotes(&survey, readNotes(survey.path));
  return survey;
}

static const char kNotesHead[] = "# Notes on swath files, written by the MB-System Central Hub: file, tab, note";

QString notesFile(const QString &datalist) {
  return (datalist.endsWith(".mb-1") ? datalist.chopped(5) : datalist) + "_notes.txt";
}

QHash<QString, QString> readNotes(const QString &datalist) {
  QHash<QString, QString> notes;
  QFile f(notesFile(datalist));
  if (!f.open(QIODevice::ReadOnly))
    return notes;
  const QDir folder = QFileInfo(datalist).absoluteDir();
  for (const QByteArray &line : f.read(20000000).split('\n')) {
    const qsizetype tab = line.indexOf('\t');
    if (tab > 0 && !line.startsWith('#'))
      notes[QDir::cleanPath(folder.absoluteFilePath(QString::fromUtf8(line.left(tab))))] = QString::fromUtf8(line.mid(tab + 1)).trimmed();
  }
  return notes;
}

bool writeNote(const QString &datalist, const QStringList &files, const QString &note, QString *error) {
  const QString path = notesFile(datalist), text = note.simplified();
  const QDir folder = QFileInfo(datalist).absoluteDir();
  QStringList lines;
  if (QFile f(path); f.exists()) {
    if (!f.open(QIODevice::ReadOnly)) {
      *error = path + ": " + f.errorString();
      return false;
    }
    lines = QString::fromUtf8(f.readAll()).split('\n');
    if (lines.first().trimmed() != kNotesHead) {
      *error = path + " is another file, not one with notes of the Hub.";
      return false;
    }
    const QSet<QString> now(files.begin(), files.end());
    lines.removeIf([&](const QString &l) {
      return l.trimmed().isEmpty() || (!l.startsWith('#') && now.contains(QDir::cleanPath(folder.absoluteFilePath(l.section('\t', 0, 0)))));
    });
  }
  else
    lines << kNotesHead;
  if (!text.isEmpty())
    for (const QString &file : files)
      lines << folder.relativeFilePath(file) + '\t' + text;
  std::sort(lines.begin() + 1, lines.end());
  const QByteArray bytes = lines.join('\n').toUtf8() + '\n';
  QSaveFile f(path);
  if (f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() && f.commit())
    return true;
  *error = path + ": " + f.errorString();
  return false;
}

void fillNotes(SurveyItem *survey, const QHash<QString, QString> &notes) {
  survey->note = survey->kind == SurveyItem::Kind::File ? notes.value(survey->path) : QString();
  for (SurveyItem &i : survey->items)
    fillNotes(&i, notes);
}

SurveyCount countFiles(const SurveyItem &item, const QSet<QString> &off) {
  SurveyCount c;
  if (item.kind == SurveyItem::Kind::File) {
    c.files = 1;
    c.on = !off.contains(item.path);
    c.locked = item.locked;
    c.states[int(item.state)] = 1;
  }
  for (const SurveyItem &i : item.items) {
    const SurveyCount d = countFiles(i, off);
    c.files += d.files;
    c.on += d.on;
    c.locked += d.locked;
    for (int s = 0; s < 7; s++)
      c.states[s] += d.states[s];
  }
  return c;
}

QString datalistText(const SurveyItem &survey, const QSet<QString> &off, const QString &folder) {
  QString t;
  if (survey.kind == SurveyItem::Kind::File && !off.contains(survey.path) && survey.state != FileState::Missing) {
    t = survey.use == ListEntry::Use::Processed ? "P:" : survey.use == ListEntry::Use::Raw ? "R:" : "";
    t += QDir(folder).relativeFilePath(survey.path);
    if (survey.format != 0) {
      t += QString(" %1").arg(survey.format);
      if (survey.weight >= 0)
        t += QString(" %1").arg(survey.weight, 0, 'f', 6);
    }
    t += '\n';
  }
  for (const SurveyItem &i : survey.items)
    t += datalistText(i, off, folder);
  return t;
}

QStringList findDatalists(const QString &folder) {
  QStringList l = QDir(folder).entryList({"*.mb-1"}, QDir::Files, QDir::Name);
  /* the usual name, then others that begin with it, then those that mbgrid writes beside its grids */
  auto rank = [&folder](const QString &name) {
    return name == "datalist.mb-1" ? 0 : QFileInfo::exists(folder + '/' + name.chopped(5) + ".grd") ? 3 : name.startsWith("datalist") ? 2 : 1;
  };
  std::stable_sort(l.begin(), l.end(), [&rank](const QString &a, const QString &b) { return rank(a) < rank(b); });
  return l;
}

} // namespace hub
