/*--------------------------------------------------------------------
 *    The MB-system:  mbhub_stand_ins.h  30/12/2026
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
/* Small bash scripts that take the place of the MB-System programs in the tests. */
#ifndef MBHUB_STAND_INS_H_
#define MBHUB_STAND_INS_H_

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#include "hub_runner.h"

/* false: no bash on this computer (Windows without that of the MB-System installer), nothing can run */
inline bool canRun() {
  hub::completePath(QCoreApplication::applicationDirPath());
  return !hub::findBash(QCoreApplication::applicationDirPath()).isEmpty();
}

/* bash starts the script itself; for the Hub, Windows needs a file with an ending that it knows */
inline bool makeProgram(const QString &path) {
#ifdef Q_OS_WIN
  QFile f(path + ".cmd");
  const QString bash = QDir::toNativeSeparators(hub::findBash(QCoreApplication::applicationDirPath()));
  return f.open(QIODevice::WriteOnly) && f.write(("@\"" + bash + "\" \"%~dp0" + QFileInfo(path).fileName() + "\" %*\r\n").toLocal8Bit()) > 0;
#else
  return QFile::setPermissions(path, QFile::permissions(path) | QFile::ExeOwner);
#endif
}

inline void beforePath(const QString &folder) {
  qputenv("PATH", (QDir::toNativeSeparators(folder) + QDir::listSeparator()).toLocal8Bit() + qgetenv("PATH"));
}

#endif
