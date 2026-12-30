/*--------------------------------------------------------------------
 *    The MB-system:  hub_selection.cc  27/12/2026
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
/* The steps of a script for a part of the survey: other datalists, other names of the results. */
#include "hub_selection.h"

#include <algorithm>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>

#include "hub_history.h"

namespace hub {

namespace {

const QString kMark = QStringLiteral("_selection");

/* a name in the script, and what stands for it */
struct Token {
  QString from, to;
  bool stem = false; // also with an ending: map, map.grd, map_sd.grd
  QRegularExpression in_word, in_shell;
};

Token token(const QString &from, const QString &to, bool stem) {
  Token t{from, to, stem, {}, {}};
  const QString name = QRegularExpression::escape(from);
  const QString end = stem ? "(?=$|[.=?+,:]|_(?:sd|num|tiff)(?![A-Za-z0-9]))" : "(?=$|[=?+,:])";
  /* behind an option: -Imap.grd, --input=map.grd, -MNIdatalist.mb-1 */
  t.in_word = QRegularExpression("(^(?:--[\\w-]+=|-[A-Za-z]{1,3})?|[:=,])(?:\\./)*" + name + end);
  t.in_shell = QRegularExpression("(?:^|[^\\w./-]|[^\\w./-]-[A-Za-z]{1,3}|(?<![\\w.])\\./)" + name + "(?![\\w-])");
  return t;
}

class Tokens {
public:
  bool add(const QString &from, const QString &to, bool stem) {
    if (from.isEmpty() || from == to || known_.contains(from))
      return false;
    known_ << from;
    list_ << token(from, to, stem);
    std::stable_sort(list_.begin(), list_.end(), [](const Token &a, const Token &b) { return a.from.size() > b.from.size(); });
    return true;
  }
  QString apply(QString word) const {
    for (const Token &t : list_)
      if (word.contains(t.from))
        word.replace(t.in_word, "\\1" + QString(t.to).replace("\\", "\\\\"));
    return word;
  }
  bool in(const QString &shell) const {
    return std::any_of(list_.begin(), list_.end(), [&shell](const Token &t) { return shell.contains(t.from) && shell.contains(t.in_shell); });
  }
  qsizetype size() const { return list_.size(); }

private:
  QVector<Token> list_;
  QSet<QString> known_;
};

/* the survey, the files that are off, and their names before and after processing */
struct Files {
  QSet<QString> all, off;
  void take(const SurveyItem &item, const QSet<QString> &switched) {
    if (item.kind == SurveyItem::Kind::File)
      for (const QString &name : {item.path, preprocessedName(item.path), processedFile(item.path)}) {
        all << name;
        if (switched.contains(item.path))
          off << name;
      }
    for (const SurveyItem &i : item.items)
      take(i, switched);
  }
  bool holds(const QString &path) const { return all.contains(path) || all.contains(preprocessedName(path)); }
  bool isOff(const QString &path) const { return off.contains(path) || (!all.contains(path) && off.contains(preprocessedName(path))); }
};

void collect(const SurveyItem &item, QVector<const SurveyItem *> *files) {
  if (item.kind == SurveyItem::Kind::File)
    *files << &item;
  for (const SurveyItem &i : item.items)
    collect(i, files);
}

bool known(const QString &file) { return !file.isEmpty() && !file.contains(QRegularExpression("[$`{*?\\n]")) && !file.contains("files in "); }

/* what the program writes, by the words of the command: gmt grdcut -Gout.grd, cp in out */
bool plainOutputs(const Node &node, const QVector<Word> &words, const QHash<QString, QString> &settings, QStringList *files) {
  static const QStringList quiet = {"rm", "echo", "ls", "cat", "head", "tail", "touch", "open", "xdg-open", "wc", "sort", "grep", "awk", "sed", "cut", "chmod", "test", "[", "printf"};
  static const QStringList last = {"cp", "mv", "ln", "ps2pdf", "convert", "magick", "gdal_translate", "gdalwarp", "ps2eps", "pdftoppm"};
  QStringList w;
  for (const Word &x : words)
    w << replaceSettings(x.pattern, settings);
  if (node.command == "gmt") {
    static const QRegularExpression to("^-G([^,/]*\\.[A-Za-z]\\w*)"), figure("^-F(.+)");
    for (int i = 1; i < w.size(); i++) {
      if (const QRegularExpressionMatch m = to.match(w[i]); m.hasMatch())
        *files << m.captured(1);
      if (w[i] == "=" && i + 1 < w.size())
        *files << w[i + 1].section('=', 0, 0);
      if (const QRegularExpressionMatch m = figure.match(w[i]); w.value(1).endsWith("psconvert") && m.hasMatch())
        *files << m.captured(1);
    }
    if ((w.value(1) == "grdconvert" || w.value(1) == "grdreformat") && w.size() > 3 && !w[3].startsWith('-'))
      *files << w[3].section('=', 0, 0);
    if (w.value(1) == "begin" || w.value(1) == "figure")
      *files << w.value(2);
    return true;
  }
  if (last.contains(node.command)) {
    QStringList names;
    for (int i = 1; i < w.size(); i++)
      if (!w[i].startsWith('-'))
        names << w[i];
    if (names.size() > 1)
      *files << names.last();
    return true;
  }
  return quiet.contains(node.command);
}

/* the values of the settings at each step */
QVector<QHash<QString, QString>> settingsAt(const Workflow &workflow) {
  QVector<QHash<QString, QString>> settings(workflow.nodes().size());
  QHash<QString, QString> now;
  int node = 0;
  for (const Statement &s : workflow.script().statements)
    if (s.kind == StatementKind::Assignment) {
      const QString &p = s.words.first().pattern;
      now[p.section('=', 0, 0)] = replaceSettings(p.section('=', 1), now);
    }
    else if (node < settings.size())
      settings[node++] = now;
  return settings;
}

/* one step with the other names; *changed: it uses one of them */
QString rewriteStep(const Node &node, const Statement &s, const QHash<QString, QString> &settings, const Tokens &tokens,
                    QVector<QPair<QString, QString>> add, bool *changed) {
  *changed = false;
  auto word = [&](const Word &w) {
    const QString before = replaceSettings(w.pattern, settings), after = tokens.apply(before);
    if (after == before)
      return w.raw;
    *changed = true;
    return quotedWord(after);
  };
  QString text;
  for (int k = 0; k < s.words.size(); k++) {
    text += s.words[k].before + (k == 0 ? s.words[k].raw : word(s.words[k]));
    if (k > 0 || !node.description)
      continue;
    for (const Pin &p : node.inputs)
      if (p.type == "datalist" && !p.given && !p.from.isEmpty() && tokens.apply(p.file) != p.file)
        add << qMakePair(p.from, tokens.apply(p.file));
    for (const QPair<QString, QString> &a : add)
      if (const Option *o = node.description->option(a.first)) {
        text += commandText(QString(), {newArgument(*o, a.second, OptionStyle::Long)});
        *changed = true;
      }
  }
  QString tail = s.redirection;
  for (const Word &w : {s.output, s.input})
    if (!w.raw.isEmpty())
      if (const QString other = word(w); other != w.raw)
        tail.replace(tail.lastIndexOf(w.raw), w.raw.size(), other);
  return text + tail;
}

} // namespace

QString selectionName(const QString &file) {
  static const QRegularExpression ending("(?<=[^/])\\.[A-Za-z]\\w{0,7}$");
  const QRegularExpressionMatch m = ending.match(file);
  return m.hasMatch() ? file.left(m.capturedStart()) + kMark + m.captured(0) : file + kMark;
}

QStringList selectionResults(const QString &file) {
  QStringList found;
  const int start = int(file.lastIndexOf('/')) + 1;
  for (int i = start + 1; i < file.size(); i++) // map.grd.ps, map_sd.grd: the ending may begin at each
    if ((file[i] == '.' || file[i] == '_') && !file.mid(i).startsWith(kMark) && !file.left(i).endsWith(kMark))
      if (const QString name = file.left(i) + kMark + file.mid(i); QFileInfo(name).isFile())
        found << name;
  return found;
}

QString selectionList(const QString &datalist) {
  return "mbhub_runs/selection/" + QString(datalist).replace("../", "up/").replace(QRegularExpression("^[~/]+"), "").replace('/', '_');
}

Selection selectFiles(const Workflow &workflow, const QVector<int> &steps, const SurveyItem &survey, const QSet<QString> &off, const QString &folder,
                      const QSet<int> &current) {
  Selection result;
  const QVector<Node> &nodes = workflow.nodes();
  const int count = int(nodes.size());
  const QDir dir(folder);
  auto fail = [&result](const QString &why) {
    result.error = why;
    return result;
  };
  static const QRegularExpression leaves("^(cd|pushd|popd)\\b");
  for (int i = 0; i < count && !steps.isEmpty() && i <= *std::max_element(steps.begin(), steps.end()); i++)
    if (!nodes[i].off && workflow.script().statements[nodes[i].statement].text.contains(leaves))
      return fail(QString("Step %1 goes to another folder. Such a script can only run on all files.").arg(i + 1));

  Files files;
  files.take(survey, off);

  const QVector<QHash<QString, QString>> settings = settingsAt(workflow);
  QVector<bool> whole(count, false), in_survey(count, false);
  for (int i = 0; i < count; i++) {
    whole[i] = nodes[i].kind == NodeKind::Described && nodes[i].description->described["whole_survey"].toBool();
    for (const Pin &p : nodes[i].outputs)
      in_survey[i] = in_survey[i] || p.in_survey;
  }

  /* the datalists */
  Tokens lists;
  QStringList names;
  auto addName = [&names](const QString &name) {
    const bool processed = name.endsWith("p.mb-1");
    for (const QString &n : {name, processed ? name.chopped(6) + ".mb-1" : name.chopped(5) + "p.mb-1"})
      if (!names.contains(n))
        names << n;
  };
  addName(dir.relativeFilePath(survey.path));
  for (const Node &n : nodes)
    for (const Pin &p : n.inputs)
      if (!n.off && !p.listed && p.file.endsWith(".mb-1") && p.type == "datalist" && known(p.file))
        addName(p.file);
  QHash<QString, int> on; // files, by the name of the list
  QStringList others;
  for (const QString &name : names) {
    const QString base = name.endsWith("p.mb-1") ? name.chopped(6) + ".mb-1" : QString();
    const QString path = dir.absoluteFilePath(name.startsWith("~/") ? QDir::homePath() + name.mid(1) : name);
    const QString here = selectionList(name), own_folder = dir.absoluteFilePath("mbhub_runs/selection");
    if (!base.isEmpty() && !QFileInfo::exists(path) && names.contains(base) && QFileInfo::exists(dir.absoluteFilePath(base))) {
      /* not made yet: the processed files of the other list */
      result.datalists << qMakePair(here, "$PROCESSED\n" + QFileInfo(selectionList(base)).fileName() + " -1\n");
      lists.add(name, here, false);
      on[name] = -1;
      continue;
    }
    if (!QFileInfo::exists(path))
      continue;
    const SurveyItem list = readSurvey(path, nullptr, false);
    QVector<const SurveyItem *> found;
    collect(list, &found);
    if (std::none_of(found.begin(), found.end(), [&files](const SurveyItem *f) { return files.holds(f->path); })) {
      others << name;
      continue;
    }
    QSet<QString> gone;
    int left = 0;
    bool processed = true;
    for (const SurveyItem *f : found) {
      const bool is_on = !files.isOff(f->path);
      left += is_on && f->state != FileState::Missing;
      processed = processed && f->use == ListEntry::Use::Processed;
      if (!is_on)
        gone << f->path;
    }
    QString text = datalistText(list, gone, own_folder);
    if (processed) // the same as mbdatalist writes it
      text = "$PROCESSED\n" + text.replace(QRegularExpression("^P:", QRegularExpression::MultilineOption), "");
    result.datalists << qMakePair(here, text);
    on[name] = left;
    lists.add(name, here, false);
  }

  /* steps that write one of these lists: they would fill it with all files again */
  QVector<bool> lists_files(count, false), lists_processed(count, false);
  for (int i = 0; i < count; i++) {
    const Node &n = nodes[i];
    const Statement &s = workflow.script().statements[n.statement];
    auto replaced = [&on](const QString &file) { return on.contains(QDir::cleanPath(file)); };
    if (n.off || n.kind == NodeKind::Shell)
      continue;
    if (!s.output.raw.isEmpty() && replaced(replaceSettings(s.output.pattern, settings[i])))
      lists_files[i] = true;
    else if (n.kind == NodeKind::Plain) {
      QStringList written;
      plainOutputs(n, s.words, settings[i], &written);
      lists_files[i] = std::any_of(written.begin(), written.end(), replaced);
    }
    else if (std::any_of(n.outputs.begin(), n.outputs.end(), [&](const Pin &p) { return p.type == "datalist" && replaced(p.file); })) {
      if (n.command == "mbdatalist") // it may do more than this
        lists_processed[i] = true;
      else
        lists_files[i] = std::all_of(n.outputs.begin(), n.outputs.end(), [](const Pin &p) { return p.type == "datalist"; });
    }
  }

  QHash<int, QVector<QPair<QString, QString>>> extra; // options that the script leaves to their defaults
  auto rewrite = [&](int i, const Tokens &tokens, bool *changed) {
    return rewriteStep(nodes[i], workflow.script().statements[nodes[i].statement], settings[i], tokens, extra.value(i), changed);
  };

  Tokens tokens = lists;
  QHash<int, QString> unsafe; // steps that cannot run on a selection, and why
  QVector<bool> uses(count, false);
  Script script;
  Workflow now;
  for (int round = 0; round < 12; round++) {
    const qsizetype before = tokens.size();
    script = workflow.script();
    for (int i = 0; i < count; i++) {
      const Node &n = nodes[i];
      if (n.off || whole[i])
        continue;
      Statement &s = script.statements[n.statement];
      if (n.kind == NodeKind::Shell) {
        if (tokens.in(s.text))
          unsafe[i] = "it is more than one command";
        continue;
      }
      Tokens own = in_survey[i] ? lists : tokens;
      if (in_survey[i]) // its own files only: what it notes for the swath files is of the whole survey
        for (const Pin &p : n.outputs)
          if (!p.in_survey && p.given)
            own.add(p.stem, tokens.apply(p.stem), !p.bare);
      bool changed = false;
      s.text = rewrite(i, own, &changed);
      uses[i] = changed;
      if (!changed && !(n.command == "gmt" && s.words.value(1).value == "begin"))
        continue;
      if (n.kind == NodeKind::Plain) {
        QStringList written;
        const bool sure = plainOutputs(n, s.words, settings[i], &written);
        if (!s.output.raw.isEmpty())
          written << replaceSettings(s.output.pattern, settings[i]);
        if (!sure)
          unsafe[i] = "it is not known which files " + n.command + " writes";
        else if (n.command == "rm" && lists.in(workflow.script().statements[n.statement].text))
          unsafe[i] = "it removes a datalist";
        for (const QString &f : written)
          if (!known(f))
            unsafe[i] = "the name of its result is not known before it runs";
          else if (f != "/dev/null" && tokens.apply(f) == f)
            tokens.add(f, selectionName(f), !f.contains('.'));
        continue;
      }
      for (const Pin &p : n.outputs) {
        if (p.in_survey || p.from.isEmpty() || p.type == "datalist" || p.file == "/dev/null")
          continue;
        if (!known(p.file) || !known(p.stem))
          unsafe[i] = "the name of its result is not known before it runs";
        else if (tokens.apply(p.file) != p.file || tokens.apply(p.stem) != p.stem)
          continue;
        else if (!p.given || std::any_of(n.inputs.begin(), n.inputs.end(), [&p](const Pin &in) { return in.from == p.from; })) {
          /* named after a file of all files, or by default: with a name of its own */
          const QString key = p.given ? n.description->described["outputs"].toArray().first()["file"].toString().section('{', 1).section(QRegularExpression("[|:}]"), 0, 0) : p.from;
          const QPair<QString, QString> option(key, p.bare || p.given ? selectionName(p.stem) : p.stem + kMark);
          if (!extra.contains(i) && n.description->option(key))
            extra[i] << option;
        }
        else if (p.stem.size() < 3)
          unsafe[i] = "the name of its result, " + p.stem + ", is too short to be told from other words";
        else
          tokens.add(p.stem, p.bare ? selectionName(p.stem) : p.stem + kMark, !p.bare);
      }
    }
    now = Workflow::fromText(script.text(), *workflow.catalog());
    if (now.nodes().size() != count)
      return fail("The script cannot be changed for a part of the files.");
    /* what follows from the new names: map_selection.cmd makes map_selection.ps */
    for (int i = 0; i < count; i++)
      if (now.nodes()[i].outputs.size() == nodes[i].outputs.size())
        for (int k = 0; k < nodes[i].outputs.size(); k++) {
          const QString &a = nodes[i].outputs[k].file, &b = now.nodes()[i].outputs[k].file;
          if (!nodes[i].outputs[k].in_survey && a != b && known(a) && known(b) && tokens.apply(a) != b)
            tokens.add(a, b, false);
        }
    if (tokens.size() == before && round > 0)
      break;
  }

  for (int i = 0; i < count; i++)
    if (lists_processed[i]) {
      QVector<Argument> left;
      bool more = false;
      for (const Argument &a : now.nodes()[i].arguments)
        if (a.key != "datalistp") {
          left << a;
          more = more || (a.key != "input" && a.key != "verbose");
        }
      const Edit e = now.withArguments(i, left);
      if (more && e.ok())
        now = Workflow::fromText(e.text, *workflow.catalog());
      else
        lists_files[i] = true;
    }

  auto only_swath = [](const Node &n) { // and datalists, which the Hub writes for the run
    return n.kind == NodeKind::Described && std::any_of(n.outputs.begin(), n.outputs.end(), [](const Pin &p) { return p.in_survey; }) &&
           std::all_of(n.outputs.begin(), n.outputs.end(), [](const Pin &p) { return p.in_survey || p.type == "datalist"; });
  };
  /* a step before it, in this run, changes the swath files or makes something that it reads */
  auto changes = [&](int i) {
    return std::any_of(result.steps.begin(), result.steps.end(), [&](int j) { return in_survey[j]; }) ||
           std::any_of(workflow.wires().begin(), workflow.wires().end(), [&](const Wire &w) { return !w.isOrder() && w.to == i && result.steps.contains(w.from); });
  };
  for (int i : steps) {
    if (i < 0 || i >= count || nodes[i].off)
      continue;
    const Node &n = nodes[i];
    const QString step = QString("Step %1, %2").arg(i + 1).arg(n.kind == NodeKind::Shell ? n.title : n.command);
    if (lists_files[i]) {
      result.notes << step + ", is left out: the Hub makes the list itself, with the files that are on.";
      continue;
    }
    if (current.contains(i) && (whole[i] || only_swath(n)) && !changes(i)) {
      result.notes << step + ", is left out: " + (whole[i] ? "its result for the whole survey is" : "its files are") + " up to date.";
      continue;
    }
    if (whole[i]) {
      result.notes << step + ", uses all files: " + (in_survey[i] ? "what it writes for one depends on the others." : "its result is for the whole survey.");
      result.steps << i;
      continue;
    }
    for (const Pin &p : n.inputs)
      if (p.type == "datalist" && p.file.endsWith(".mb-1") && !p.listed) {
        if (on.value(p.file, -1) == 0)
          return fail(step + ": no file of " + p.file + " is on.");
        if (others.contains(p.file))
          result.notes << step + ", uses " + p.file + " as it is: none of its files is in Survey Files.";
        else if (!on.contains(p.file) && tokens.apply(p.file) == p.file) // else mbgrid writes it with its grid
          return fail(step + ": the datalist " + p.file + (known(p.file) ? " is not there yet." : " is not known before the script runs.") + " Run the script on all files first.");
      }
    if (!unsafe.contains(i) && uses[i] && !lists_processed[i]) // that one writes no list any more
      for (int k = 0; k < n.outputs.size(); k++) {
        const Pin &p = n.outputs[k];
        if (!p.in_survey && p.file != "/dev/null" && (k >= now.nodes()[i].outputs.size() || now.nodes()[i].outputs[k].file == p.file))
          unsafe[i] = "it would write over " + p.file;
      }
    if (unsafe.contains(i))
      result.notes << step + ", is left out: " + unsafe[i] + ".";
    else
      result.steps << i;
  }
  if (result.steps.isEmpty())
    return fail(result.notes.isEmpty() ? QString("There is nothing to run.") : result.notes.join(' '));
  result.text = now.script().text();
  return result;
}

static bool linkFolder(const QString &target, const QString &link) {
#ifdef Q_OS_WIN // a junction: symbolic links need special rights
  if (QDir::cleanPath(QFileInfo(link).junctionTarget()) == target)
    return true;
  QProcess p;
  p.setNativeArguments(QString("/d /c mklink /J \"%1\" \"%2\"").arg(QDir::toNativeSeparators(link), QDir::toNativeSeparators(target)));
  p.start(qEnvironmentVariable("ComSpec", "cmd.exe"), QStringList());
  return p.waitForFinished(5000) && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
#else
  return QFileInfo(link).symLinkTarget() == target || QFile::link(target, link);
#endif
}

/* For programs that end the path at a blank: the folders with one in links without, beside the list.
 * What they write there is in the folder itself. */
static QString withLinks(const QString &text, const QString &folder) {
  static const QRegularExpression entry("^((?:[PR]:)?)([^\\n]* [^\\n]*)/([^/ \\n]+(?: [-+.\\d ]*)?)$");
  QStringList lines = text.split('\n');
  for (QString &line : lines) {
    const QRegularExpressionMatch m = entry.match(line);
    if (!m.hasMatch())
      continue;
    const QString target = QDir::cleanPath(QDir(folder).absoluteFilePath(m.captured(2)));
    const QString link = "folder_" + QString::fromLatin1(QCryptographicHash::hash(target.toUtf8(), QCryptographicHash::Md5).toHex().left(8));
    if (linkFolder(target, folder + '/' + link))
      line = m.captured(1) + link + '/' + m.captured(3);
  }
  return lines.join('\n');
}

bool writeDatalists(const Selection &selection, const QString &folder, QString *error) {
  auto write = [error](const QString &path, const QString &text) {
    QSaveFile f(path);
    const QByteArray bytes = text.toUtf8();
    if (f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() && f.commit())
      return true;
    *error = path + ": " + f.errorString();
    return false;
  };
  for (const QPair<QString, QString> &d : selection.datalists) {
    const QString path = folder + '/' + d.first;
    QDir().mkpath(QFileInfo(path).path());
    if (!write(path, d.second))
      return false;
  }
  for (const QPair<QString, QString> &d : selection.datalists) {
    const QString path = folder + '/' + d.first;
    int files = 0;
    if (!filesNotRead(path, &files))
      continue;
    if (const QString text = withLinks(d.second, QFileInfo(path).path()); text != d.second && !write(path, text))
      return false;
    if (const int missed = filesNotRead(path, &files)) {
      *error = QString("The installed version of MB-System does not read %1 of these %2 files, which have a blank in their name.").arg(missed).arg(files);
      return false;
    }
  }
  return true;
}

/*--------------------------------------------------------------------*/

ReadableStep readableStep(const Workflow &workflow, int step) {
  ReadableStep result;
  const Node &node = workflow.nodes()[step];
  static const QRegularExpression leaves("^(cd|pushd|popd)\\b");
  for (int i = 0; i < step; i++) // the names are those in the working folder
    if (const Node &n = workflow.nodes()[i]; !n.off && workflow.script().statements[n.statement].text.contains(leaves))
      return result;
  const Statement &before = workflow.script().statements[node.statement];
  /* cp and the like would pass the other names on */
  if (node.off || node.kind != NodeKind::Described || !node.command.startsWith("mb") || (node.command == "mbdatalist" && !before.output.raw.isEmpty()))
    return result;
  const QHash<QString, QString> settings = settingsAt(workflow).at(step);
  Tokens lists;
  auto add = [&](const Pin &p) {
    if (p.type != "datalist" || p.listed || !p.file.endsWith(".mb-1") || !known(p.file) || p.file.startsWith('~'))
      return;
    const QString name = "mbhub_runs/all_files/" + QFileInfo(selectionList(p.file)).fileName();
    if (lists.add(p.file, name, false))
      result.datalists << qMakePair(p.file, name);
  };
  for (const Pin &p : node.inputs)
    add(p);
  /* also inside of other options, as the track lines of a plot: -MNIdatalistp.mb-1 */
  for (const Node &n : workflow.nodes())
    for (const Pin &p : n.inputs) {
      Tokens one;
      one.add(p.file, "x", false);
      if (p.type == "datalist" && std::any_of(before.words.begin(), before.words.end(), [&](const Word &w) {
            const QString word = replaceSettings(w.pattern, settings);
            return one.apply(word) != word;
          }))
        add(p);
    }
  bool changed = false;
  Script script = workflow.script();
  const QString text = rewriteStep(node, script.statements[node.statement], settings, lists, {}, &changed);
  if (!changed)
    return {};
  script.statements[node.statement].text = text;
  const Workflow other = Workflow::fromText(script.text(), *workflow.catalog());
  if (other.nodes().size() != workflow.nodes().size() || other.nodes()[step].outputs.size() != node.outputs.size())
    return {};
  for (int k = 0; k < node.outputs.size(); k++) // named after the datalist: they would go elsewhere
    if (!node.outputs[k].in_survey && other.nodes()[step].outputs[k].file != node.outputs[k].file)
      return {};
  result.text = text;
  return result;
}

bool writeReadable(const ReadableStep &step, const QString &folder) {
  bool needed = false;
  int files = 0;
  for (const QPair<QString, QString> &d : step.datalists) {
    const QString from = QDir(folder).absoluteFilePath(d.first);
    if (!QFileInfo(from).isFile())
      return false;
    needed = needed || filesNotRead(from, &files) > 0;
  }
  if (!needed)
    return false;
  for (const QPair<QString, QString> &d : step.datalists) {
    const QString to = folder + '/' + d.second, beside = QFileInfo(to).path();
    QDir().mkpath(beside);
    const QByteArray text = withLinks(datalistText(readSurvey(QDir(folder).absoluteFilePath(d.first), nullptr, false), {}, beside), beside).toUtf8();
    QSaveFile f(to);
    if (!f.open(QIODevice::WriteOnly) || f.write(text) != text.size() || !f.commit())
      return false;
  }
  return true;
}

} // namespace hub
