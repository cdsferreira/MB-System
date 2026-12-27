/*--------------------------------------------------------------------
 *    The MB-system:  hub_template.cc  26/12/2026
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

#include "hub_template.h"

#include <algorithm>

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>

#include "hub_workflow.h"

namespace hub {

Template readTemplate(const QString &name, const QString &source) {
  Template t;
  t.name = name;
  t.source = source;
  t.source.replace("\r\n", "\n");
  QStringList lines = t.source.split('\n');
  /* the header stands at the top, before or after the #! line */
  int at = lines.first().startsWith("#!") ? 1 : 0;
  while (at < lines.size() && lines[at].startsWith("#:")) {
    const QString line = lines.takeAt(at).mid(2).trimmed();
    const QString key = line.section(':', 0, 0).trimmed(), value = line.section(':', 1).trimmed();
    if (key == "title")
      t.title = value;
    else if (key == "about")
      t.about = value;
    else if (key == "fits")
      t.fits = value.split(' ', Qt::SkipEmptyParts);
    else if (key == "ask") {
      const QStringList part = value.split('|');
      TemplateField x;
      x.key = part.value(0).trimmed();
      x.optional = x.key.endsWith('?');
      x.key.remove('?');
      x.question = part.value(1).trimmed();
      if (x.question.isEmpty())
        x.question = x.key;
      x.value = part.value(2).trimmed();
      x.check = part.value(3).trimmed();
      t.fields << x;
    } else
      t.unknown << key;
  }
  if (t.title.isEmpty())
    t.title = name;
  t.body = lines.join('\n');
  return t;
}

QString Template::problem() const {
  static const QRegularExpression name_rule("^[A-Za-z][A-Za-z0-9_]*$"), used("@([A-Z][A-Z0-9_]+)(:[a-z]+)?@");
  if (!unknown.isEmpty())
    return "the line \"#: " + unknown.first() + "\" is not known; there are title, about, fits and ask";
  if (body.trimmed().isEmpty())
    return "it has no commands";
  for (const QString &f : fits)
    if (!f.startsWith('.') && f != "datalist" && f != "preprocessed" && f != "processed")
      return "\"" + f + "\" in the line fits is not known; there are endings as .all, datalist, preprocessed and processed";
  QStringList keys;
  for (const TemplateField &f : fields) {
    if (!name_rule.match(f.key).hasMatch())
      return "\"" + f.key + "\" in an ask line is not a name: use letters, digits and _";
    if (keys.contains(f.key))
      return f.key + " is asked for twice";
    if (!f.check.isEmpty() && f.check != "number" && f.check != "suffix")
      return "the check \"" + f.check + "\" of " + f.key + " is not known; there are number and suffix";
    if (!body.contains(QRegularExpression('@' + f.key + "(:processed|:preprocessed)?@")))
      return f.key + " is asked for, but @" + f.key + "@ is not in the script";
    keys << f.key;
  }
  for (auto m = used.globalMatch(body); m.hasNext();) {
    const QRegularExpressionMatch x = m.next();
    if (!keys.contains(x.captured(1)))
      return x.captured() + " is in the script, but there is no ask line for " + x.captured(1);
    if (!x.captured(2).isEmpty() && x.captured(2) != ":processed" && x.captured(2) != ":preprocessed")
      return x.captured() + " is not known; there are :processed and :preprocessed";
  }
  return {};
}

Template newTemplate(const QString &script) {
  return readTemplate(QString(), "#: title: \n#: about: \n" + (script.isEmpty() ? QString("#!/bin/bash\n") : script));
}

QString ownTemplateFolder() {
  const QString set = qEnvironmentVariable("MBHUB_TEMPLATES");
  return QDir::cleanPath(set.isEmpty() ? QDir::homePath() + "/.mbhub/templates" : QDir(set).absolutePath());
}

QVector<Template> loadTemplates() {
  QVector<Template> list;
  for (const QString &folder : {ownTemplateFolder(), QString(":/mbhub/catalogue/templates")}) {
    const QDir dir(folder);
    for (const QString &file : dir.entryList({"*.sh"}, QDir::Files)) {
      QFile f(dir.filePath(file));
      if (!f.open(QIODevice::ReadOnly))
        continue;
      Template t = readTemplate(file.chopped(3), QString::fromUtf8(f.readAll()));
      t.built_in = folder.startsWith(':');
      const auto own = std::find_if(list.begin(), list.end(), [&t](const Template &o) { return o.name == t.name; });
      if (own != list.end()) {
        own->built_in = true;
        continue;
      }
      if (!t.built_in)
        t.path = f.fileName();
      list << t;
    }
  }
  std::sort(list.begin(), list.end(), [](const Template &a, const Template &b) {
    return QString::compare(a.title, b.title, Qt::CaseInsensitive) < 0;
  });
  return list;
}

bool saveTemplate(const QString &name, const QString &source, bool replace, QString *error) {
  static const QRegularExpression rule("^[\\w][\\w-]*$", QRegularExpression::UseUnicodePropertiesOption);
  if (!rule.match(name).hasMatch()) {
    *error = "The file name may have letters, digits, _ and - only.";
    return false;
  }
  const QString folder = ownTemplateFolder(), path = folder + '/' + name + ".sh";
  if (!replace && QFileInfo::exists(path)) {
    *error = path + " exists already.";
    return false;
  }
  if (!QDir().mkpath(folder)) {
    *error = folder + ": cannot make this folder.";
    return false;
  }
  QSaveFile f(path);
  const QByteArray text = source.toUtf8();
  if (!f.open(QIODevice::WriteOnly) || f.write(text) != text.size() || !f.commit()) {
    *error = path + ": " + f.errorString();
    return false;
  }
  return true;
}

QString Template::fill(const QHash<QString, QString> &values, QString *error) const {
  /* one word for bash, wherever it stands in an option */
  static const QRegularExpression plain("^[\\w.+~/][\\w.+,%:=/-]*$", QRegularExpression::UseUnicodePropertiesOption);
  static const QRegularExpression number("^[0-9]*\\.?[0-9]+$"), suffix("^\\.[\\w.-]+$");
  const QString mistake = problem();
  if (!mistake.isEmpty()) {
    *error = "This template has a mistake: " + mistake + ".";
    return {};
  }
  QString text = body;
  for (const TemplateField &f : fields) {
    const QString v = values.value(f.key, f.value).trimmed();
    QString why;
    if (v.isEmpty())
      why = f.optional ? QString() : "is needed";
    else if (f.check == "number" && (!number.match(v).hasMatch() || v.toDouble() <= 0))
      why = "must be a number above 0";
    else if (f.check == "suffix" && !suffix.match(v).hasMatch())
      why = "must begin with a dot, as .all";
    else if (!plain.match(v).hasMatch())
      why = "must have no blanks and no signs that bash reads in its own way";
    else if (text.contains('@' + f.key + ":processed@") && !v.endsWith(".mb-1"))
      why = "must be a datalist, with the ending .mb-1";
    if (!why.isEmpty()) {
      *error = f.question + ": " + why + ".";
      return {};
    }
    const QRegularExpression maybe("\\[\\[([^\\]]*@" + f.key + "[@:][^\\]]*)\\]\\]");
    text.replace(maybe, v.isEmpty() ? QString() : QString("\\1"));
    text.replace('@' + f.key + ":processed@", v.endsWith(".mb-1") ? v.chopped(5) + "p.mb-1" : v);
    text.replace('@' + f.key + ":preprocessed@", preprocessedName('*' + v).mid(1));
    text.replace('@' + f.key + '@', v);
  }
  /* mbgrid and mbmosaic write a list with the name of the grid */
  for (const TemplateField &f : fields) {
    const QString v = values.value(f.key, f.value).trimmed();
    if (!v.isEmpty() && f.check.isEmpty() && text.contains(QRegularExpression("(^|[\\s=])" + QRegularExpression::escape(v) + "\\.mb-1(\\s|$)"))) {
      *error = f.question + ": another name is needed, " + v + ".mb-1 is a datalist of this workflow.";
      return {};
    }
  }
  return text;
}

} // namespace hub
