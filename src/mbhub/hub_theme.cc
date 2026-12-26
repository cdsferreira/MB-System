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

#include <QHash>

namespace hub {

Work workOf(const QString &command) {
  static const QHash<QString, Work> kinds = [] {
    QHash<QString, Work> k;
    auto put = [&k](Work work, const char *names) {
      for (const QString &n : QString(names).split(' '))
        k[n] = work;
    };
    put(Work::Prepare, "mb7k2jstar mbabsorption mbauvloglist mbconfig mbcopy mbctdlist mbdatalist mbdefaults mbextractsegy mbfnv2navlab mbformat mbgpstide mbimagelist mblevitus "
                       "mbm_copy mbm_makedatalist mbm_makesvp mbm_multicopy mbm_multidatalist mbm_utm mbmakedatalist mbmakeplatform mbminirovnav mbnavlab2fnv mbotps mbphins2fnv "
                       "mbpreprocess mbsvpbest mbsvpextract mbsvpselect mbtime mbusbl2fnv");
    put(Work::Process, "mbbackangle mbbackpattern mbfilter mbgetphotocorrection mbimagecorrect mbm_multiprocess mbm_rollerror mbnavadjustmerge mbphotogrammetry mbprocess mbrolltimelag mbset "
                       "mbsslayout");
    put(Work::Edit, "mbareaclean mbclean mbdumpesf mbedit mbedit-qt mbeditviz mbeditviz-qt mbgetesf mbhistory mbnavadjust mbnavadjust-qt mbnavedit mbnavedit-qt mbvelocitytool mbvelocitytool-qt "
                    "mbvoxelclean");
    put(Work::Grid, "mbbackara mbbackclass mbgrid mbm_arc2grd mbm_grdcut mbmosaic mbphotomosaic mbsegygrid");
    put(Work::Show, "mbgrd2octree mbgrdtilemaker mbgrdviz mbgrdviz-qt mbhistogram mbinfo mblist mbm_grd2arc mbm_grd3dplot mbm_grdinfo mbm_grdplot mbm_grdtiff mbm_histplot mbm_plot mbm_stat "
                    "mbm_xyplot mbmapscale mbnavlist mbphoto2tiles mbpy_3dtiles mbpy_grd3dplot mbpy_grdplot mbpy_grdtiff mbpy_histplot mbpy_plot mbpy_xyplot mbroutetime mbsegyinfo mbsegylist "
                    "mbsegypsd mbsvplist mbswath2las mbtiff2png mbwcdview");
    return k;
  }();
  return kinds.value(command, Work::Other);
}

Work workOf(const Node &node) {
  if (node.kind != NodeKind::Described)
    return Work::Other;
  return node.command == "bash" || node.command == "sh" ? Work::Show : workOf(node.command); // a plot script
}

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
