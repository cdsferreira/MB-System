/*--------------------------------------------------------------------
 *    The MB-system:  hub_theme.h  26/12/2026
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
/* Colours of the drawing: MB-System's Haxby palette on a deep blue background. */
#ifndef HUB_THEME_H_
#define HUB_THEME_H_

#include <QColor>

#include "hub_workflow.h"

namespace hub {

/* from deep to shallow, as the work goes from raw files to plots */
enum class Work { Prepare, Process, Edit, Grid, Show, Other };

Work workOf(const QString &command); // Other: not in the list
Work workOf(const Node &node);

namespace theme {
inline const QColor kBackground(11, 22, 64), kBody(22, 37, 94), kFrame(95, 127, 208), kText(230, 241, 255), kFaint(160, 180, 224);
inline const QColor kSelected(144, 212, 255);
inline const QColor kOrder(255, 107, 107); // running order
/* The amber, red and blue of these signs are in no header. */
inline const QColor kOutdated(245, 150, 0), kFailed(255, 82, 82), kRunning(80, 170, 255);

QColor header(Work work);
QColor onHeader(Work work); // text
QColor line(Work work);     // lines and pins: light enough for the background
QString legend();           // rich text: the kinds of work with their colours
} // namespace theme

} // namespace hub

#endif
