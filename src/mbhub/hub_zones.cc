/*--------------------------------------------------------------------
 *    The MB-system:  hub_zones.cc  27/12/2026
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
/* Kinds of work, and the zones of a workflow: parts of the script that are run again as a whole. */
#include "hub_workflow.h"

#include <algorithm>

#include <QHash>
#include <QRegularExpression>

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

void Workflow::findZones() {
  zones_.clear();
  int at = 0, node = 0; // place in the text, nodes before it
  bool open = false;
  auto look = [&](const QString &comments, bool line_start) {
    for (int begin = line_start ? 0 : int(comments.indexOf('\n')) + 1; line_start || begin > 0; line_start = false) {
      const int stop = int(comments.indexOf('\n', begin)), end = stop < 0 ? int(comments.size()) : stop + 1;
      const QString name = zoneName(comments.mid(begin, end - begin));
      if (!name.isEmpty()) {
        if (open)
          zones_.last().last = node - 1;
        zones_ << Zone{name, node, -1, at + begin, end - begin};
        open = true;
      }
      else if (open && QStringView(comments).mid(begin, end - begin).trimmed() == kZoneEnd) {
        Zone &z = zones_.last();
        z.last = node - 1;
        z.end_at = at + begin;
        z.end_length = end - begin;
        open = false;
      }
      begin = stop < 0 ? 0 : end;
    }
  };
  bool line_start = true;
  for (const Statement &s : script_.statements) {
    look(s.leading, line_start);
    at += int(s.leading.size() + s.written().size() + s.trailing.size());
    line_start = s.trailing.endsWith('\n');
    node += s.kind != StatementKind::Assignment;
  }
  look(script_.tail, line_start);
  if (open)
    zones_.last().last = node - 1;
}

int Workflow::zoneOf(int node) const {
  for (int i = 0; i < zones_.size(); i++)
    if (node >= zones_[i].first && node <= zones_[i].last)
      return i;
  return -1;
}

Edit Workflow::withText(const QString &text) const {
  const Script again = parseScript(text);
  bool same = again.statements.size() == script_.statements.size();
  for (int i = 0; same && i < again.statements.size(); i++)
    same = again.statements[i].text == script_.statements[i].text && again.statements[i].off == script_.statements[i].off;
  Edit e;
  if (!same) {
    e.error = "Not changed: bash would read the script differently afterwards.";
    return e;
  }
  e.text = text;
  for (int i = 0; i < nodes_.size(); i++)
    e.from << i;
  return e;
}

/* the text with other comments: what is needed to change its zones */
Workflow Workflow::withSameSteps(const QString &text) const {
  Workflow w;
  w.catalog_ = catalog_;
  w.script_ = parseScript(text);
  w.nodes_ = nodes_;
  w.findZones();
  return w;
}

QString Workflow::withoutZone(int zone) const {
  const Zone &z = zones_[zone];
  QString text = this->text();
  /* its end stays as the end of the zone before that its steps join */
  const bool joins = !z.isEmpty() && zone > 0 && zones_[zone - 1].end_at < 0 && !zones_[zone - 1].isEmpty();
  if (z.end_at >= 0 && !joins)
    text.remove(z.end_at, z.end_length);
  return text.remove(z.at, z.length);
}

static QString nameProblem(const Workflow &w, const QString &name, int zone) {
  if (name.isEmpty())
    return "The zone needs a name.";
  for (int i = 0; i < w.zones().size(); i++)
    if (i != zone && w.zones()[i].name == name && !w.zones()[i].isEmpty())
      return "There is a zone " + name + " already.";
  return {};
}

/* a heading between two rulers */
static const QRegularExpression &headingRule() {
  static const QRegularExpression rule("^#[-=*#_~]{3,}\\n#[^\\n]*\\w[^\\n]*\\n#[-=*#_~]{3,}$", QRegularExpression::MultilineOption);
  return rule;
}

Edit Workflow::startZone(int node, const QString &given) const {
  const QString name = given.simplified();
  Edit e;
  for (int i = 0; i < zones_.size(); i++)
    if (!zones_[i].isEmpty() && zones_[i].first == node)
      e.error = QString("Step %1 begins the zone %2 already.").arg(node + 1).arg(zones_[i].name);
  if (e.ok())
    e.error = nameProblem(*this, name, -1);
  if (!e.ok())
    return e;
  QString text = this->text();
  /* the lines of zones that have no steps any more go away */
  for (int i = int(zones_.size()) - 1; i >= 0; i--)
    if (zones_[i].isEmpty())
      return withSameSteps(withoutZone(i)).startZone(node, name);
  /* On a line of its own: above the last heading since the step before, and so above the settings
   * below the heading, else above the comments right above the step. */
  const int before = node > 0 ? nodes_[node - 1].statement + 1 : 0;
  int from = 0, line = 0, heading = -1;
  for (int i = 0; i <= nodes_[node].statement; i++) {
    const Statement &s = script_.statements[i];
    from = line;
    if (i >= before)
      for (auto m = headingRule().globalMatch(s.leading); m.hasNext();)
        heading = from + int(m.next().capturedStart());
    if (const qsizetype end = s.leading.lastIndexOf(kZoneEnd); i >= before && end >= 0 && heading < from + end)
      heading = -1; // the zone before ends below it
    line += int(s.leading.size() + (i < nodes_[node].statement ? s.written().size() + s.trailing.size() : 0));
  }
  if (heading >= 0)
    line = heading;
  while (heading < 0 && line > from && (text[line - 1] == ' ' || text[line - 1] == '\t'))
    line--;
  while (heading < 0 && line > from && text[line - 1] == '\n') {
    const int above = line < 2 ? 0 : int(text.lastIndexOf('\n', line - 2)) + 1;
    const QString t = text.mid(above, line - above).trimmed();
    if (above < from || !t.startsWith('#') || t.startsWith("#!") || t == kZoneEnd)
      break;
    line = above;
  }
  const bool alone = line == 0 || text[line - 1] == '\n'; // else behind another command and a ;
  text.insert(line, (alone ? "" : "\n") + kZoneMark + name + '\n');
  return withText(text);
}

Edit Workflow::endZone(int node) const {
  Edit e;
  int zone = -1;
  for (int i = 0; i < zones_.size(); i++)
    if (!zones_[i].isEmpty() && zones_[i].first <= node)
      zone = i;
  if (zone < 0)
    e.error = QString("There is no zone that could end with step %1. Start one first.").arg(node + 1);
  else if (zones_[zone].last == node)
    e.error = QString("The zone %1 ends with step %2 already.").arg(zones_[zone].name).arg(node + 1);
  if (!e.ok())
    return e;
  int at = 0;
  for (int i = 0; i <= nodes_[node].statement; i++) {
    const Statement &s = script_.statements[i];
    at += int(s.leading.size() + s.written().size() + s.trailing.size());
  }
  QString text = this->text();
  const Zone &z = zones_[zone];
  if (z.end_at >= 0) {
    text.remove(z.end_at, z.end_length);
    if (z.end_at < at)
      at -= z.end_length;
  }
  text.insert(at, (at == 0 || text[at - 1] == '\n' ? "" : "\n") + kZoneEnd + '\n');
  return withText(text);
}

Edit Workflow::renameZone(int zone, const QString &given) const {
  const QString name = given.simplified();
  Edit e;
  e.error = nameProblem(*this, name, zone);
  if (!e.ok())
    return e;
  QString text = this->text();
  const Zone &z = zones_[zone];
  const bool ends = text.mid(z.at, z.length).endsWith('\n');
  return withText(text.replace(z.at, z.length, kZoneMark + name + (ends ? "\n" : "")));
}

Edit Workflow::removeZone(int zone) const {
  return withText(withoutZone(zone));
}

/* The two borders for which the most steps are in the zone of their kind of work. Work that comes
 * again later, such as a grid that a correction needs, does not cut a zone in two. */
Edit Workflow::suggestZones() const {
  Edit e;
  if (std::any_of(zones_.begin(), zones_.end(), [](const Zone &z) { return !z.isEmpty(); }))
    e.error = "The script has zones already.";
  else if (nodes_.isEmpty())
    e.error = "The script has no steps.";
  if (!e.ok())
    return e;
  const int n = int(nodes_.size());
  QVector<double> before[3]; // steps of this kind among the first i
  for (int k = 0; k < 3; k++) {
    before[k].fill(0, n + 1);
    for (int i = 0; i < n; i++) {
      const Work w = workOf(nodes_[i]);
      const int kind = w == Work::Prepare ? 0 : w == Work::Process || w == Work::Edit ? 1 : w == Work::Grid || w == Work::Show ? 2 : -1;
      before[k][i + 1] = before[k][i] + (kind == k);
    }
  }
  /* better at a heading between two rulers, a little better behind an empty line */
  auto gap = [this, n](int i) {
    if (i <= 0 || i >= n)
      return 0.0;
    QString comments; // also those above settings between the steps
    for (int s = nodes_[i - 1].statement + 1; s <= nodes_[i].statement; s++)
      comments += script_.statements[s].leading;
    return headingRule().match(comments).hasMatch() ? 3.0 : comments.contains('\n') ? 0.25 : 0.0;
  };
  QVector<double> gaps(n + 1);
  for (int i = 0; i <= n; i++)
    gaps[i] = gap(i);
  int first = 0, second = 0;
  double best = -1;
  for (int i = 0; i <= n; i++)
    for (int j = i; j <= n; j++) {
      const double fit = before[0][i] + before[1][j] - before[1][i] + before[2][n] - before[2][j] + gaps[i] + (j > i ? gaps[j] : 0);
      if (fit > best) {
        best = fit;
        first = i;
        second = j;
      }
    }
  struct Part {
    int from, to;
    const char *name;
  };
  e = withText(text());
  for (const Part &p : {Part{0, first, "Preprocessing"}, Part{first, second, "Editing and processing"}, Part{second, n, "Gridding and plotting"}})
    if (p.from < p.to && e.ok())
      e = withSameSteps(e.text).startZone(p.from, p.name);
  return e;
}

} // namespace hub
