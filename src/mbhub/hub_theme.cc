/*--------------------------------------------------------------------
 *    The MB-system:  hub_theme.cc  26/12/2026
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

#include "hub_theme.h"

namespace hub {

namespace theme {

QColor header(Work work) {
  switch (work) {
  case Work::Prepare: return QColor(37, 57, 175);
  case Work::Process: return QColor(31, 111, 229); // Haxby's 40 127 251, darker for the white text
  case Work::Edit: return QColor(50, 190, 255);
  case Work::Grid: return QColor(138, 236, 174);
  case Work::Show: return QColor(240, 236, 121);
  case Work::Other: break;
  }
  return QColor(95, 110, 122);
}

QColor onHeader(Work work) { return work == Work::Edit || work == Work::Grid || work == Work::Show ? kBackground : QColor(Qt::white); }

QColor line(Work work) {
  switch (work) {
  case Work::Prepare: return QColor(124, 142, 255);
  case Work::Process: return QColor(64, 148, 255);
  case Work::Other: return QColor(160, 175, 190);
  default: return header(work);
  }
}

QString legend() {
  QString t;
  for (const auto &[work, name] : {std::pair(Work::Prepare, "prepare"), std::pair(Work::Process, "process"), std::pair(Work::Edit, "edit"), std::pair(Work::Grid, "grid"),
                                   std::pair(Work::Show, "plot, list, export"), std::pair(Work::Other, "other")})
    t += QString("<span style=\"background-color:%1\">&nbsp;&nbsp;&nbsp;&nbsp;</span>&nbsp;%2&nbsp;&nbsp;&nbsp;").arg(header(work).name(), QString(name).replace(" ", "&nbsp;"));
  return t;
}

} // namespace theme
} // namespace hub
