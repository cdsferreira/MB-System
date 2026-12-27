/*--------------------------------------------------------------------
 *    The MB-system:  hub_template.h  26/12/2026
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
/* Ready-made workflows: bash scripts with a few values to fill in (catalogue/templates).
 *
 *   #: title: Name in the list
 *   #: about: What it does
 *   #: fits: .all .ALL      files that it can start with, for the start page: endings, or datalist (any
 *                           files), preprocessed or processed (a datalist of such files)
 *   #: ask: NAME | Question | default | number      NAME? may stay empty; number or suffix: checked
 *   #!/bin/bash
 *   mbgrid --input=@LIST@[[ --spacing=@SIZE@]]      [[ ]] is left out if a value in it is empty
 *
 * @LIST:processed@ is the datalist of the processed files, @SUFFIX:preprocessed@ the ending that
 * mbpreprocess gives. Own templates are files of the same kind in ownTemplateFolder(); one with the
 * name of a built-in template is used in its place. The start page fills in the fields with the check
 * suffix, DATALIST and FILE. */
#ifndef HUB_TEMPLATE_H_
#define HUB_TEMPLATE_H_

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

namespace hub {

struct TemplateField {
  QString key, question, value, check;
  bool optional = false;
};

struct Template {
  QString name, title, about;
  QString source;     // the whole file
  QString path;       // of an own template, else empty
  bool built_in = false; // there is a built-in template of this name
  QVector<TemplateField> fields;
  QStringList fits;
  QStringList unknown; // header lines that are not known
  QString body;
  QString problem() const; // a mistake in the template itself, else empty
  /* the script; empty, with a message, if a value cannot be used */
  QString fill(const QHash<QString, QString> &values, QString *error) const;
};

Template readTemplate(const QString &name, const QString &source);
/* the text to start an own template from a script */
Template newTemplate(const QString &script);
/* own and built-in ones, by title */
QVector<Template> loadTemplates();
/* $MBHUB_TEMPLATES, else .mbhub/templates in the home folder; it may not exist yet */
QString ownTemplateFolder();
/* writes an own template; replace: also over one that is there */
bool saveTemplate(const QString &name, const QString &source, bool replace, QString *error);

} // namespace hub

#endif
