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
#include "hub_folder.h"

#include <algorithm>

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include "hub_files.h"

namespace hub {

namespace {

struct Maker {
  const char *suffix, *name;
};
/* endings that only sonar files have */
constexpr Maker kRaw[] = {{".all", "Kongsberg"},       {".kmall", "Kongsberg"},     {".s7k", "Reson and Norbit"}, {".gsf", "Generic Sensor Format"},
                          {".hsx", "Hysweep"},         {".xse", "L3 ELAC"},         {".jsf", "EdgeTech"},         {".xtf", "Triton"},
                          {".r2sc", "R2Sonic"},        {".segy", "SEG-Y sub-bottom data"}, {".sgy", "SEG-Y sub-bottom data"}, {".seg", "SEG-Y sub-bottom data"}};

const Maker *rawKind(const QString &suffix) {
  for (const Maker &m : kRaw)
    if (suffix.compare(m.suffix, Qt::CaseInsensitive) == 0)
      return &m;
  return nullptr;
}

QString suffixOf(const QString &name) {
  const int dot = name.lastIndexOf('.');
  return dot < 0 ? QString() : name.mid(dot);
}

void sortKinds(QVector<FileKind> *kinds) {
  std::stable_sort(kinds->begin(), kinds->end(), [](const FileKind &a, const FileKind &b) { return a.count > b.count; });
}

struct Names {
  QVector<FileKind> raw, preprocessed;
  bool processed = false;
};

Names lookAtNames(const QString &folder) {
  static const QRegularExpression swath("^\\.mb\\d{1,3}$");
  Names found;
  const QStringList names = QDir(folder).entryList(QDir::Files, QDir::Name);
  const QSet<QString> all(names.begin(), names.end());
  auto add = [](QVector<FileKind> *kinds, const QString &suffix, const QString &name) {
    for (FileKind &k : *kinds)
      if (k.suffix == suffix) {
        k.count++;
        k.p = k.p || name.chopped(suffix.size()).endsWith('p');
        return;
      }
    kinds->append({suffix, 1, name, name.chopped(suffix.size()).endsWith('p')});
  };
  for (const QString &name : names) {
    const QString suffix = suffixOf(name);
    if (rawKind(suffix))
      add(&found.raw, suffix, name);
    else if (swath.match(suffix).hasMatch()) {
      const QString root = name.chopped(suffix.size());
      if (root.endsWith('p') && all.contains(root.chopped(1) + suffix)) // made by mbprocess
        found.processed = true;
      else
        add(&found.preprocessed, suffix, name);
    }
  }
  sortKinds(&found.raw);
  sortKinds(&found.preprocessed);
  return found;
}

/* the first swath file in the order of the datalist, and their number */
void countListed(const SurveyItem &item, DataFolder *folder) {
  for (const SurveyItem &i : item.items) {
    if (i.kind != SurveyItem::Kind::File) {
      countListed(i, folder);
      continue;
    }
    folder->listed++;
    if (rawKind(suffixOf(i.name)))
      folder->lists_raw = true;
  }
}

} // namespace

DataFolder lookAtFolder(const QString &path, const std::atomic<bool> *cancel) {
  DataFolder d;
  const QDir dir(path);
  d.path = QDir::cleanPath(dir.absolutePath());
  d.there = !path.isEmpty() && dir.exists();
  if (!d.there)
    return d;
  const Names here = lookAtNames(d.path);
  d.raw = here.raw;
  d.preprocessed = here.preprocessed.value(0);
  d.processed = here.processed;
  for (const QString &name : findDatalists(d.path)) {
    if (cancel && *cancel)
      return d;
    /* the list of the processed files and those beside grids are not the survey */
    if ((name.endsWith("p.mb-1") && dir.exists(name.chopped(6) + ".mb-1")) || dir.exists(name.chopped(5) + ".grd"))
      continue;
    DataFolder as = d;
    countListed(readSurvey(dir.filePath(name), cancel, false), &as);
    if (as.listed == 0)
      continue;
    as.datalist = name;
    as.lists_processed = dir.exists(name.chopped(5) + "p.mb-1");
    /* a list of preprocessed files is further than one of the raw files */
    if (d.datalist.isEmpty() || (d.lists_raw && !as.lists_raw))
      d = as;
    if (!d.lists_raw)
      break;
  }
  for (const QString &name : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
    if ((cancel && *cancel) || d.below.size() >= 50)
      return d;
    const Names n = lookAtNames(dir.filePath(name));
    FileKind k{name, 0, {}};
    for (const QVector<FileKind> *kinds : {&n.raw, &n.preprocessed})
      if (k.count == 0 && !kinds->isEmpty()) {
        k.count = kinds->first().count;
        k.first = kinds->first().first;
      }
    if (k.count > 0)
      d.below << k;
  }
  return d;
}

static QString filesOf(int count, const QString &what) { return QString("%1 %2%3").arg(count).arg(what, count == 1 ? " file" : " files"); }

QStringList describe(const DataFolder &d) {
  if (!d.there)
    return {"This folder is not there."};
  QStringList l;
  for (const FileKind &k : d.raw)
    l << filesOf(k.count, k.suffix) + " (" + rawKind(k.suffix)->name + ")";
  if (d.preprocessed.count > 0)
    l << filesOf(d.preprocessed.count, d.preprocessed.suffix) + " (preprocessed" + (d.processed ? ", some also processed)" : ")");
  if (!d.datalist.isEmpty())
    l << QString("the datalist %1 with %2").arg(d.datalist, filesOf(d.listed, "swath"));
  if (l.isEmpty() && d.below.isEmpty())
    l << "No sonar files and no datalist in this folder.";
  else if (l.isEmpty())
    l << "No sonar files here, but in the folders inside:";
  return l;
}

QVector<Offer> findOffers(const DataFolder &d, const QVector<Template> &templates) {
  QVector<Offer> raw, survey;
  for (const Template &t : templates) {
    if (!t.problem().isEmpty())
      continue;
    Offer o;
    o.form = t;
    /* the first word that fits; a folder can have several kinds of files */
    for (const QString &what : t.fits) {
      if (what.startsWith('.')) {
        const auto k = std::find_if(d.raw.begin(), d.raw.end(), [&what](const FileKind &f) { return f.suffix == what; });
        if (k == d.raw.end())
          continue;
        for (const TemplateField &f : t.fields)
          if (f.check == "suffix")
            o.values[f.key] = k->suffix;
          else if (f.key == "FILE")
            o.values[f.key] = k->first;
        o.about = o.values.contains("FILE") ? k->first : filesOf(k->count, k->suffix);
        o.p = k->p;
        raw << o;
        break;
      }
      QString list = d.datalist;
      const bool make = (list.isEmpty() || d.lists_raw) && what != "processed" && d.preprocessed.count > 0;
      if (make) {
        list = "datalist.mb-1";
        o.first_step = "# Lists the swath files\nmbm_makedatalist -S" + d.preprocessed.suffix + " -P -O" + list;
        o.p = d.preprocessed.p;
        if (QFileInfo::exists(d.path + '/' + list)) // names the raw files, and is kept
          continue;
      }
      else if (list.isEmpty() || (what != "datalist" && d.lists_raw) || (what == "processed" && !d.lists_processed))
        continue;
      if (what == "processed")
        list = list.chopped(5) + "p.mb-1";
      for (const TemplateField &f : t.fields)
        if (f.key == "DATALIST")
          o.values[f.key] = list;
      o.about = make ? filesOf(d.preprocessed.count, d.preprocessed.suffix) : list + ", " + filesOf(d.listed, "swath");
      survey << o;
      break;
    }
  }
  /* what changes nothing comes first */
  std::stable_partition(survey.begin(), survey.end(), [](const Offer &o) { return o.form.fits.contains("datalist"); });
  /* then: what is preprocessed already before the raw files */
  const bool further = !d.datalist.isEmpty() && !d.lists_raw;
  return further ? survey + raw : raw + survey;
}

QString offeredScript(const Offer &o, const QString &filled) {
  QString text = filled;
  if (!o.first_step.isEmpty() && !filled.isEmpty())
    text.insert(filled.startsWith("#!") ? int(filled.indexOf('\n')) + 1 : 0, o.first_step + '\n');
  if (o.p) {
    static const QRegularExpression leaves_out("^(mbm_makedatalist .*) -P(?= |$)", QRegularExpression::MultilineOption);
    text.replace(leaves_out, "\\1");
    text.remove("; -P leaves out the processed files of an earlier run").remove("; -P leaves out processed files");
  }
  return text;
}

} // namespace hub
