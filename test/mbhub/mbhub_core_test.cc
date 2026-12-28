/*--------------------------------------------------------------------
 *    The MB-system:  mbhub_core_test.cc  26/12/2026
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
/* The script reader and the options, without a window. */
#include <cstdio>

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QRegularExpression>
#include <QTemporaryDir>

#include "hub_catalog.h"
#include "hub_files.h"
#include "hub_runner.h"
#include "hub_script.h"
#include "hub_workflow.h"

static int failures = 0;
#define CHECK(x)                                                                                                                 \
  do {                                                                                                                           \
    if (!(x)) {                                                                                                                  \
      printf("line %d failed: %s\n", __LINE__, #x);                                                                              \
      failures++;                                                                                                                \
    }                                                                                                                            \
  } while (0)

using namespace hub;

static QString kinds(const QString &t) {
  const Script s = parseScript(t);
  CHECK(s.text() == t);
  QString k;
  for (const Statement &x : s.statements)
    k += x.kind == StatementKind::Command ? 'c' : x.kind == StatementKind::Assignment ? 'a' : 's';
  return k;
}

static QString zonesOf(const Workflow &w) {
  QStringList l;
  for (const Zone &z : w.zones())
    l << QString("%1:%2-%3").arg(z.name).arg(z.first + 1).arg(z.last + 1);
  return l.join(' ');
}

static void zones(const Catalog &cat) {
  auto read = [&](const QString &t) { return Workflow::fromText(t, cat); };
  const QString text = "#!/bin/bash\n# about\nA=1\nmbdatalist -Z\n\n#zone# Edit  it \n# clean\nmbclean\nmbprocess\n#zone# Grid\nmbgrid -Oa\n";
  const Workflow w = read(text);
  CHECK(w.text() == text && zonesOf(w) == "Edit it:2-3 Grid:4-4");
  CHECK(w.zoneOf(0) == -1 && w.zoneOf(1) == 0 && w.zoneOf(3) == 1);
  CHECK(w.dump().contains("zone Edit it: steps 2 to 3\n"));
  CHECK(zonesOf(read("mbclean #zone# No\nmbclean '\n#zone# No\n'\n# #zone# No\n#zone#\n#zone# \n")).isEmpty()); // only lines of their own
  CHECK(zonesOf(read("#zone# A\n#zone# B\nmbclean\n#zone# C")) == "A:1-0 B:1-1 C:2-1");

  /* the lines stay when the steps change */
  CHECK(zonesOf(read(w.removeStep(1).text)) == "Edit it:2-2 Grid:3-3");
  CHECK(zonesOf(read(w.removeStep(3).text)) == "Edit it:2-3 Grid:4-3");
  CHECK(zonesOf(read(w.insertStep(2, "mbinfo").text)) == "Edit it:2-4 Grid:5-5"); // the zone of the step before
  CHECK(zonesOf(read(w.insertStep(0, "mbinfo").text)) == "Edit it:3-4 Grid:5-5");
  CHECK(zonesOf(read(w.moveStep(1, 2).text)) == "Edit it:2-3 Grid:4-4");
  CHECK(zonesOf(read(w.moveStep(2, 3).text)) == "Edit it:2-2 Grid:3-4"); // into the zone of the step that it passes
  CHECK(zonesOf(read(w.moveStep(3, 2).text)) == "Edit it:2-4 Grid:5-4");
  CHECK(zonesOf(read(w.moveStep(0, 3).text)) == "Edit it:1-2 Grid:3-4");
  CHECK(zonesOf(read(w.switchSteps({1, 3}, false).text)) == "Edit it:2-3 Grid:4-4");
  CHECK(zonesOf(read(w.replaceStep(1, "mbinfo\nmblist").text)) == "Edit it:2-4 Grid:5-5");

  /* changes of the zones: only their lines */
  const Edit named = w.renameZone(0, " New \n name ");
  CHECK(named.ok() && named.text == QString(text).replace("Edit  it ", "New name"));
  CHECK(w.removeZone(0).text == QString(text).remove("#zone# Edit  it \n"));
  CHECK(!w.renameZone(0, "Grid").ok() && !w.renameZone(0, "  ").ok() && !w.startZone(1, "x").ok() && !w.startZone(0, "Grid").ok());
  CHECK(w.startZone(0, "Start").text == QString(text).replace("mbdatalist", "#zone# Start\nmbdatalist"));
  CHECK(w.startZone(2, "Apply").text == QString(text).replace("mbprocess", "#zone# Apply\nmbprocess"));
  CHECK(read("#!/bin/bash\n# clean\nmbclean; mbprocess\n").startZone(0, "A").text == "#!/bin/bash\n#zone# A\n# clean\nmbclean; mbprocess\n");
  CHECK(zonesOf(read(read("mbclean; mbprocess\n").startZone(1, "A").text)) == "A:2-2");
  CHECK(zonesOf(read(read("#zone# A\n#zone# B\nmbclean\n").startZone(0, "A").text)).isEmpty()); // B begins there
  CHECK(read("#zone# B\n#off# mbclean\n#zone# A\n").renameZone(0, "A").ok()); // an empty zone has no right to its name
  CHECK(read("#zone# A\nmbclean\n#zone# B\n# note\n").startZone(0, "C").ok() == false);
  CHECK(read("mbclean\n#zone# B\n# note\n").startZone(0, "B").text == "#zone# B\nmbclean\n# note\n"); // the line without steps goes

  /* zones that end before the next one */
  const QString five = "mbinfo a\nmbinfo b\nmbinfo c\nmbinfo d\nmbinfo e\n";
  const Workflow v = read(read(five).startZone(1, "A").text);
  const Workflow u = read(v.endZone(2).text);
  CHECK(u.text() == "mbinfo a\n#zone# A\nmbinfo b\nmbinfo c\n#zone end#\nmbinfo d\nmbinfo e\n" && zonesOf(u) == "A:2-3" && u.zoneOf(3) == -1);
  CHECK(!u.endZone(2).ok() && !u.endZone(0).ok());
  CHECK(zonesOf(read(u.endZone(1).text)) == "A:2-2" && zonesOf(read(u.endZone(3).text)) == "A:2-4"); // shorter and longer
  CHECK(u.endZone(3).text.count("#zone end#") == 1 && u.removeZone(0).text == five);
  const Workflow t = read(u.startZone(3, "B").text); // right behind the end
  CHECK(zonesOf(t) == "A:2-3 B:4-5");
  const Workflow s = read(u.startZone(2, "C").text); // divides it
  CHECK(zonesOf(s) == "A:2-2 C:3-3" && s.removeZone(1).text == u.text() && zonesOf(read(s.removeZone(0).text)) == "C:3-3");
  CHECK(zonesOf(read(u.insertStep(2, "mblist").text)) == "A:2-4" && zonesOf(read(u.moveStep(3, 2).text)) == "A:2-4" && zonesOf(read(u.moveStep(2, 3).text)) == "A:2-2");
  CHECK(zonesOf(read(read(u.removeStep(1).text).removeStep(1).text)) == "A:2-1");
  CHECK(zonesOf(read("#zone end#\nmbinfo a\n#zone# A\nmbinfo b; mbinfo c\n")) == "A:2-3");
  CHECK(read("#zone# A\nmbinfo b; mbinfo c").endZone(0).text == "#zone# A\nmbinfo b;\n#zone end#\n mbinfo c");
  CHECK(zonesOf(read(read("#zone# A\nmbinfo b\nA=1\n#==\nmbinfo c\n#===\n# T\n#===\n#zone end#\n# x\nmbinfo d").startZone(2, "B").text)) == "A:1-2 B:3-3");

  /* the proposal */
  auto proposed = [&](const QString &t) { return zonesOf(read(read(t).suggestZones().text)); };
  CHECK(proposed("mbdatalist -Z\nmbpreprocess\nmbclean\nmbgrid -Ot\nmbbackangle\nmbprocess\nmbgrid -Oa\nmbm_grdplot -Ia.grd\n") ==
        "Preprocessing:1-2 Editing and processing:3-6 Gridding and plotting:7-8");
  CHECK(proposed("mbgrid -Oa\nmbm_grdplot -Ia.grd\n") == "Gridding and plotting:1-2");
  CHECK(proposed("echo a\necho b\n").count(':') == 1);
  CHECK(!w.suggestZones().ok() && !read("").suggestZones().ok());
  const QString heads = "#====\n# step 1\n#====\nmbdatalist -Z\nmbgrid -Oa\n\n#====\n# step 2\n#====\n# clean\nmbinfo\nmbclean\nmbprocess\n";
  CHECK(proposed(heads) == "Preprocessing:1-2 Editing and processing:3-5");
  CHECK(read(heads).suggestZones().text.contains("\n\n#zone# Editing and processing\n#====\n# step 2\n"));

  CHECK(read("mbclean\n\n#===\n# Two\n#===\n\n# size\nA=1\n\nmbgrid -Oa\n#zone# old\n").startZone(1, "B").text ==
        "mbclean\n\n#zone# B\n#===\n# Two\n#===\n\n# size\nA=1\n\nmbgrid -Oa\n"); // above its heading

  /* folded: kept with the positions, by name */
  Workflow f = w;
  f.setFolded(1, true);
  Workflow g = read(text);
  CHECK(g.applyLayout(f.layoutJson()) && !g.zones()[0].folded && g.zones()[1].folded);
}

/* a survey with two legs, files in several states */
static void survey() {
  QTemporaryDir dir;
  const QDateTime then = QDateTime::currentDateTime().addDays(-1);
  auto put = [&](const QString &name, const QByteArray &text, int minutes) {
    QDir(dir.path()).mkpath(QFileInfo(name).path());
    QFile f(dir.filePath(name));
    CHECK(f.open(QIODevice::ReadWrite | QIODevice::Truncate) && f.write(text) == text.size() && f.flush());
    CHECK(f.setFileTime(then.addSecs(60 * minutes), QFileDevice::FileModificationTime));
  };
  const QByteArray par = "## MB-System processing parameter file\nOUTFILE ap.mb59\nEDITSAVEMODE 1\nEDITSAVEFILE a.mb59.esf\nsensordepthMODE 0\nsensordepthFILE late.txt\n";
  put("list.mb-1", "# all\nleg1/datalist.mb-1 -1\nleg 2/datalist.mb-1 -1 0.25\nleg3/datalist.mb-1 -1\n", 0);
  put("leg1/datalist.mb-1", "a.mb59 59 0.5\nb.mb59\nc.all 58\nd.all 58\nsub/e.mb59 59\nsub/f.mb59\n", 0);
  put("leg 2/datalist.mb-1", "$PROCESSED\ng h.mb59\nR:i.mb59 59 2\ngone.mb59 59\n\n  not here.mb59 59\nlist.mb-1\n", 0);
  put("leg 2/list.mb-1", "../list.mb-1\n", 0); // endless
  put("leg1/late.txt", "x", 90);
  for (const char *f : {"leg1/a.mb59", "leg1/b.mb59", "leg1/c.all", "leg1/d.all", "leg1/d.mb59", "leg1/sub/e.mb59", "leg1/sub/f.mb59", "leg 2/g h.mb59", "leg 2/i.mb59"})
    put(f, "x", 0);
  put("leg1/a.mb59.par", par, 10);
  put("leg1/a.mb59.esf", "x", 20);
  put("leg1/ap.mb59", "x", 30);
  put("leg1/a.mb59.inf", "  Number of Flagged Beams:    14337      9.94%\n  Number of Flagged Beams: 1 50.00%\nStart of Data:\nTime:  12 19 2011 15:46:27.537000  JD353 (2011-12-19T15:46:27.537000)\nLon:   -11.6     Lat:    36.8     Depth:  5000.5000 meters\nSonar Depth:    6.5 m\nEnd of Data:\nLon:   -11.4     Lat:    36.8     Depth:  4000.5000 meters\n", 5);
  put("leg1/sub/e.mb59.esf", "x", 5);
  put("leg1/sub/e.mb59.lck", "x", 5);
  put("leg1/sub/f.mb59.par", QByteArray(par).replace("a.mb59", "f.mb59").replace("ap.", "fp."), 5);

  std::atomic<bool> cancel{true};
  CHECK(readSurvey(dir.filePath("list.mb-1"), &cancel).items.isEmpty());
  const SurveyItem s = readSurvey(dir.filePath("list.mb-1"));
  CHECK(s.items.size() == 3 && s.items[0].name == "leg1/datalist.mb-1" && s.items[1].name == "leg 2/datalist.mb-1" && s.items[2].state == FileState::Missing);
  const SurveyItem &one = s.items[0], &two = s.items[1];
  CHECK(one.items.size() == 5 && one.items[4].kind == SurveyItem::Kind::Folder && one.items[4].name == "sub" && one.items[4].items.size() == 2);
  CHECK(one.items[0].state == FileState::Processed && one.items[0].weight == 0.5 && one.items[0].flagged == 9.94 && one.items[0].depth == 4500.5 && one.items[1].depth < 0);
  CHECK(one.items[0].start == QDateTime::fromString("2011-12-19T15:46:27Z", Qt::ISODate));
  CHECK(one.items[1].state == FileState::Unprocessed && one.items[1].format == 59 && one.items[1].flagged < 0);
  CHECK(one.items[2].state == FileState::Raw && one.items[3].state == FileState::Preprocessed && one.items[3].why.contains("d.mb59"));
  CHECK(one.items[4].items[0].state == FileState::Edited && one.items[4].items[0].locked && one.items[4].items[1].state == FileState::Edited);
  CHECK(two.items.size() == 5 && two.items[0].name == "g h.mb59" && two.items[0].weight == 0.25 && two.items[0].use == ListEntry::Use::Processed);
  CHECK(two.items[1].weight == 2 && two.items[1].use == ListEntry::Use::Raw);
  CHECK(two.items[2].state == FileState::Missing && two.items[3].name == "not here.mb59" && two.items[3].format == 59 && two.items[4].kind == SurveyItem::Kind::List);
  auto state = [&] { return readSurvey(dir.filePath("leg1/datalist.mb-1")).items[0]; };
  put("leg1/a.mb59.esf", "x", 40);
  CHECK(state().state == FileState::Outdated && state().why == "The edits are newer than ap.mb59.");
  put("leg1/a.mb59.par", QByteArray(par).replace("depthMODE 0", "depthMODE 1").replace("EMODE 1", "EMODE 0"), 10);
  CHECK(state().why == "The sensor depth is newer than ap.mb59."); // edits are not used then

  /* notes, in a file beside the datalist; lines of other files stay */
  {
    const QString list = dir.filePath("list.mb-1"), a = dir.filePath("leg1/a.mb59"), g = dir.filePath("leg 2/g h.mb59");
    QString error;
    CHECK(readNotes(list).isEmpty() && notesFile(list) == dir.filePath("list_notes.txt"));
    CHECK(writeNote(list, {a, g}, "  noisy\touter\nbeams ", &error) && writeNote(list, {dir.filePath("gone.mb59")}, "elsewhere", &error));
    CHECK(readNotes(list).value(g) == "noisy outer beams" && readSurvey(list).items[1].items[0].note == "noisy outer beams");
    CHECK(writeNote(list, {a}, QString::fromUtf8("k\u00F6nnte besser sein"), &error) && writeNote(list, {g}, "", &error));
    CHECK(readNotes(list).size() == 2 && readNotes(list).value(a) == QString::fromUtf8("k\u00F6nnte besser sein"));
    put("leg1/datalist_notes.txt", "mine\n", 0); // another file of this name
    CHECK(!writeNote(dir.filePath("leg1/datalist.mb-1"), {a}, "x", &error) && error.contains("another file"));
  }

  /* what is on, as a datalist elsewhere */
  const SurveyItem leg = readSurvey(dir.filePath("leg1/datalist.mb-1")), other = readSurvey(dir.filePath("leg 2/datalist.mb-1"));
  const QSet<QString> off = {dir.filePath("leg1/b.mb59"), dir.filePath("leg1/sub/f.mb59")};
  const SurveyCount n = countFiles(leg, off);
  CHECK(n.files == 6 && n.on == 4 && n.locked == 1 && n.states[int(FileState::Edited)] == 2);
  CHECK(datalistText(leg, off, dir.path()) == "leg1/a.mb59 59 0.500000\nleg1/c.all 58\nleg1/d.all 58\nleg1/sub/e.mb59 59\n");
  CHECK(datalistText(other, off, dir.filePath("leg1")).startsWith("P:../leg 2/g h.mb59 59\nR:../leg 2/i.mb59 59 2.000000\n"));
  put("datalist.mb-1", "x", 0);
  put("grid.mb-1", "x", 0);
  put("grid.grd", "x", 0);
  CHECK(findDatalists(dir.path()) == QStringList({"datalist.mb-1", "list.mb-1", "grid.mb-1"}));
}

static void shells() {
  for (const char *t : {"", "mbinfo\n", "# csh\n", "#!/bin/bash\n", "#!/bin/sh -e\n", "#! /usr/bin/env bash\n", "#!/usr/bin/env -S LANG=C bash -x\n", "#!\n"})
    CHECK(hub::otherShell(t).isEmpty());
  CHECK(hub::otherShell("#!/bin/csh -f\nset x = 5\n") == "csh");
  CHECK(hub::otherShell("#!/usr/bin/env python3\n") == "python3");
}

int main() {
  shells();
  CHECK(kinds("") == "");
  CHECK(kinds("# only a comment\n\n") == "");
  CHECK(kinds("mbprocess") == "c");
  CHECK(kinds("#! /bin/bash\nmbprocess # why\n# mbgrid -I x\nmbinfo -I a\n") == "cc");
  CHECK(kinds("mbgrid -I a \\\n  -A2 \\\n  -O b\nmbprocess\n") == "cc");
  CHECK(kinds("A=1\nB=\"x y\"\nA=1 mbinfo\nA=(1 2)\n") == "aass");
  CHECK(kinds("mbinfo -I a > b\nmbinfo | grep x\nmbgrdviz &\na && b\n") == "csss");
  CHECK(kinds("a 2> b\na &> b\na > b 2>&1\na > b c\na >\nx=1 > b\na < b > c\na b>c\na >> c # d\na > >(b)\n") == "sssss" "sccc" "s");
  CHECK(kinds("a; b ; c\n") == "ccc");
  CHECK(kinds("a &&\n  b\nc\n") == "sc");
  CHECK(kinds("if [ -f x ]; then\n a\nelse\n b\nfi\nmbinfo\n") == "sc");
  CHECK(kinds("for f in *.all; do\n if a; then b; fi\ndone\nmbinfo\n") == "sc");
  CHECK(kinds("for f in a do; do b; done\nmbinfo\n") == "sc");
  CHECK(kinds("case $x in\n yes ) a;;\n (no) b;; * ) c\nesac\nmbinfo\n") == "sc");
  CHECK(kinds("case $x in a) b;; esac\nmbinfo\n") == "sc");
  CHECK(kinds("run() {\n a\n}\nmbinfo\n") == "sc");
  CHECK(kinds("run()\n{\n a\n}\nmbinfo\n") == "sc");
  CHECK(kinds("(cd x; a)\nmbinfo\n") == "sc");
  CHECK(kinds("cat <<EOF > x\nif this\nEOF\nmbinfo\n") == "sc");
  CHECK(kinds("cd /data\nexport A=1\n$PROGRAM x\n") == "sss");
  CHECK(kinds("echo if then\nmbinfo\n") == "cc");
  CHECK(kinds("echo a#b 'c # d' \"e;f\" # g\nmbinfo\n") == "cc");
  CHECK(kinds("echo $(ls | wc -l) `a;b`\nmbinfo\n") == "cc");
  CHECK(kinds("mbinfo\r\nmbinfo\r\n").size() == 2);
  for (const char *broken : {"'", "\"", "a \\", "$(", "if", "a |", ";;", ")", "}", "<<", "`", "a 'b", "${", "&", "\\"})
    kinds(broken);

  const Script q = parseScript("x -L$N:\"A (b)\" '$N' \\$N -M+l\"km\" -E75/75m!");
  const QVector<Word> &w = q.statements[0].words;
  CHECK(w.size() == 6 && w[1].value == "-L$N:A (b)" && w[1].expands);
  CHECK(w[2].value == "$N" && !w[2].expands && !w[2].pattern.contains(kExpansion));
  CHECK(w[3].value == "$N" && !w[3].expands);
  CHECK(w[4].value == "-M+lkm" && w[5].value == "-E75/75m!");

  Catalog cat;
  QString error;
  CHECK(cat.load(":/mbhub/catalogue", &error));
  if (!error.isEmpty())
    printf("%s\n", qPrintable(error));
  CHECK(cat.names().size() > 80);
  {
    auto dump = [&](const QString &text) { return Workflow::fromText(text, cat).dump(); };
    auto has = [&](const QString &text, const QStringList &lines) {
      const QString d = dump(text);
      for (const QString &l : lines)
        if (!d.contains(l + "\n")) {
          printf("missing: %s in\n%s", qPrintable(l), qPrintable(d));
          return false;
        }
      return true;
    };
    /* edits and parameters, step by step, up to mbprocess */
    CHECK(has("mbm_makedatalist -S.mb59\nmbclean -M1\nmbset -PSSRECALCMODE:1\nmbotps -I datalist.mb-1 -M\nmbprocess\n",
              {"wire 1 -> 2: datalist.mb-1", "wire 2 -> 3: *.mb59.par", "wire 3 -> 4: *.mb59.par", "wire 4 -> 5: *.mb59.par"}));
    CHECK(has("mbm_makedatalist -S.mb59\nmbgetesf -I x.mb59 -O a.mb59.esf\nmbprocess\n", {"wire 2 -> 3: a.mb59.esf"}));
    /* one file of several, and a file in an option value */
    CHECK(has("mbpreprocess --input=x.all\nmbinfo -I x.mb59 > x.txt\nmbm_stat -I x.txt\n", {"wire 1 -> 2: x.mb59", "wire 2 -> 3: x.txt"}));
    CHECK(has("mbm_makedatalist -S.all\nmbpreprocess --input=datalist.mb-1\nmblist -I a.mb59 -OXYZ > a.xyz\nmbm_xyplot -IGred:a.xyz -Oq\nbash q.cmd\n",
              {"wire 2 -> 3: *.mb59", "wire 3 -> 4: a.xyz", "wire 4 -> 5: q.cmd", "  out Plot: q.ps"}));
    CHECK(has("mbbackangle -I d.mb-1 -A2\nmbset -I d.mb-1 -PSSCORRFILE:d.mb-1_tot.sga\n", {"wire 1 -> 2: d.mb-1_tot.sga"}));
    CHECK(!dump("mbbackangle -I d.mb-1 -A2\n").contains("aga"));
    /* names made from the name of the input */
    CHECK(has("mbpy_grdplot -I a/b.c.grd --format png\nbash b.c.sh\n", {"wire 1 -> 2: b.c.sh", "  out Plot: b.c.png"}));
    CHECK(has("mbpy_grdtiff -I a.grd\nbash a_tiff.sh\nmbtiff2png --input=a.tif\n", {"wire 2 -> 3: a.tif", "  out Image: a.png (default)"}));
    CHECK(has("mbgrd2octree --input=a.grd --output=b\n", {"  out Octree: b.bo"}));
    CHECK(has("mbinfo -I a.mb59 -O -X1\n", {"  out Statistics: a.mb59_inf.json"}) && !dump("mbinfo -I a.mb59 -O -X1\n").contains(".inf\n"));
    /* > file stays when the options change */
    const Workflow w = Workflow::fromText("mbinfo -I a.mb59 \\\n  >> \"b c.txt\" # note\nmbm_stat -I old\n", cat);
    CHECK(w.rebuiltText() == w.text());
    QVector<Argument> more = w.nodes()[0].arguments;
    addArgument(&more, newArgument(*cat.command("mbinfo")->option("quick"), "", OptionStyle::Long));
    CHECK(w.withArguments(0, more).text == "mbinfo -I a.mb59 --quick \\\n  >> \"b c.txt\" # note\nmbm_stat -I old\n");
    const Edit joined = w.connect(0, -1, 1, -1, OptionStyle::Short);
    CHECK(joined.ok() && joined.text.endsWith("mbm_stat -I \"b c.txt\"\n"));
    /* the table goes to its own option, and away again */
    const Workflow t = Workflow::fromText("mbbackangle -I d.mb-1\nmbset -I d.mb-1 -PSSRECALCMODE:1\n", cat);
    const Edit table = t.connect(0, 1, 1, -1, OptionStyle::Short);
    CHECK(table.text.endsWith("mbset -I d.mb-1 -PSSRECALCMODE:1 -PSSCORRFILE:d.mb-1_tot.sga\n"));
    const Workflow u = Workflow::fromText(table.text, cat);
    for (const Wire &x : u.wires())
      if (!x.isOrder() && u.nodes()[x.from].outputs[x.from_pin].file == "d.mb-1_tot.sga")
        CHECK(u.disconnect(x).text == t.text());
    CHECK(w.newStep("mblist", OptionStyle::Long).endsWith(" > soundings.txt"));
  }
  /* every command as a new step is read again as it was written */
  for (const QString &name : cat.names())
    for (OptionStyle style : {OptionStyle::Long, OptionStyle::Short}) {
      const Workflow w = Workflow::fromText(Workflow::fromText("mbgrid -Ogrid\n", cat).newStep(name, style) + "\n", cat);
      CHECK(w.nodes().size() == 1 && w.nodes()[0].kind == NodeKind::Described && w.rebuiltText() == w.text());
    }
  int described = 0;
  for (const QString &name : cat.names())
    described += !cat.command(name)->described.isEmpty();
  CHECK(described == cat.names().size());
  /* every option, condition and field in a description exists */
  const QStringList pin_fields = {"name", "type", "file", "main", "option", "content", "must_exist", "reads_listed_files", "beside", "part", "when",
                                  "unless", "else", "strip", "suffix", "yields", "rule", "certain", "makes"};
  for (const QString &name : cat.names()) {
    const Command &c = *cat.command(name);
    const QJsonObject &d = c.described;
    auto known = [&](QString key) {
      key = key.section('[', 0, 0).section('=', 0, 0);
      while (key.startsWith('!'))
        key.remove(0, 1);
      if (key == ">" || key == "<" || key.startsWith('#') || c.option(key))
        return true;
      printf("%s has no option %s\n", qPrintable(name), qPrintable(key));
      return false;
    };
    for (const QJsonValue &v : d.value("common").toArray())
      CHECK(known(v.toString()));
    for (const char *list : {"titles", "new"})
      for (const QJsonValue &v : d.value(list).toArray())
        CHECK(v["yields"].toBool() || known(v["option"].toString()));
    for (const char *list : {"inputs", "outputs"})
      for (const QJsonValue &v : d.value(list).toArray()) {
        const QJsonObject o = v.toObject();
        for (const QString &field : o.keys())
          if (!pin_fields.contains(field)) {
            printf("%s: %s\n", qPrintable(name), qPrintable(field));
            CHECK(false);
          }
        for (const char *field : {"file", "else", "yields", "suffix"}) {
          static const QRegularExpression part("\\{([^{}]+)\\}");
          for (auto m = part.globalMatch(o[field].toString()); m.hasNext();) {
            const QString inner = m.next().captured(1);
            const int colon = inner.indexOf(':', inner.lastIndexOf(']') + 1);
            for (const QString &key : inner.left(colon < 0 ? inner.size() : colon).split('|'))
              CHECK(known(key));
          }
        }
        for (const char *field : {"when", "unless"}) {
          if (o[field].isString())
            CHECK(known(o[field].toString()));
          for (const QJsonValue &x : o[field].toArray())
            CHECK(known(x.toString()));
        }
        if (o.contains("option"))
          CHECK(known(o["option"].toString()));
      }
  }
  for (const QString &name : cat.names()) { // every option is found again by each of its names
    const Command *c = cat.command(name);
    for (const Option &o : c->options)
      for (OptionStyle style : {OptionStyle::Long, OptionStyle::Short, OptionStyle::Both}) {
        const Argument a = newArgument(o, "x 1", style);
        QVector<Argument> list;
        addArgument(&list, a);
        const Script s = parseScript(commandText(name, list));
        const QVector<Argument> read = c->parse(s.statements[0].words.mid(1));
        const bool good = read.size() == 1 && read[0].key == o.key() && read[0].value.value == a.value.value;
        if (!good)
          printf("%s %s\n", qPrintable(name), qPrintable(o.display(style)));
        CHECK(good && !o.display(style).isEmpty());
      }
  }
  auto first = [&](const QString &t) { return Workflow::fromText(t, cat).nodes()[0]; };

  Node n = first("mbgrid -NV -I a.mb-1 --data-type=2 --output g --clip 5 -Zx -F5");
  CHECK(n.arguments.size() == 8);
  CHECK(n.arguments[0].key == "use-nan" && n.arguments[1].key == "verbose" && n.arguments[1].grouped);
  CHECK(n.arguments[2].key == "input" && n.arguments[2].form == Argument::Separate && n.arguments[2].value.value == "a.mb-1");
  CHECK(n.arguments[4].key == "output" && n.arguments[4].value.value == "g");
  CHECK(n.arguments[6].unknown);
  CHECK(n.title == "Grid bathymetry" && n.outputs[0].file == "g.grd");
  CHECK(first("mbgrid --verb").arguments[0].key == "verbose");  // a clear beginning is enough
  CHECK(first("mbgrid --cube-mode=1").arguments[0].unknown);     // not clear
  CHECK(first("mbgrid \"-Omy grid\"").outputs[0].file == "my grid.grd");
  CHECK(first("mbgrid -I x.mb59").inputs[0].type == "swath");
  CHECK(first("mbgrid -M").outputs.size() == 4);

  n = first("mbm_grdplot -C -Ix.grd -G -D0/1 -MA -M B -C 5 -Y");
  CHECK(n.arguments.size() == 8);
  CHECK(n.arguments[0].form == Argument::Flag && n.arguments[6].form == Argument::Separate);
  CHECK(n.arguments[2].form == Argument::Flag && n.arguments[2].key == "G");
  CHECK(n.outputs[0].file == "x.grd.cmd");
  CHECK(first("mbm_grdplot -I x.grd -O y").outputs[0].file == "y.cmd");

  /* words that need quotes */
  CHECK(quotedWord("a") == "a" && quotedWord("$A/b") == "$A/b" && quotedWord("\"a b\"") == "\"a b\"");
  CHECK(quotedWord("a b") == "\"a b\"" && quotedWord("it's") == "\"it's\"" && quotedWord("#a") == "\"#a\"");
  CHECK(quotedWord("") == "\"\"" && quotedWord("a;b") == "\"a;b\"" && quotedWord("a \"b") == "\"a \\\"b\"");
  for (const char *odd : {"a\\", "`", "$(", "${a", "a\nb", ">", "&&", "'", "\"", "a)b", "~/x y"}) {
    const Script s = parseScript("p " + quotedWord(odd) + " q");
    CHECK(s.statements.size() == 1 && s.statements[0].words.size() == 3);
  }

  /* changes keep the line breaks, the comments and the other steps */
  const QString text = "# grid\nmbgrid -I a.mb-1 \\\n    -A2 -NV \\\n    -O g # end\nmbprocess\n";
  const Workflow e = Workflow::fromText(text, cat);
  const Command *grid = cat.command("mbgrid");
  QVector<Argument> args = e.nodes()[0].arguments;
  CHECK(e.textWithArguments(0, args, &error) == text);
  addArgument(&args, newArgument(*grid->option("clip"), "5", OptionStyle::Short));
  CHECK(e.textWithArguments(0, args, &error) == QString(text).replace("-O g", "-O g -C5"));
  addArgument(&args, newArgument(*grid->option("spacing"), "50/50/m!", OptionStyle::Long));
  removeArgument(&args, 2); // -N of -NV
  CHECK(args[2].key == "verbose");
  CHECK(e.textWithArguments(0, args, &error) ==
        "# grid\nmbgrid -I a.mb-1 \\\n    -A2 -V \\\n    -O g -C5 --spacing=50/50/m! # end\nmbprocess\n");
  removeArgument(&args, 0);
  CHECK(e.textWithArguments(0, args, &error).startsWith("# grid\nmbgrid \\\n    -A2 -V"));
  error.clear();
  args[0].value = readWord("b c"); // a value that would break the command is refused
  args[0].value.raw = "b c";
  CHECK(e.textWithArguments(0, args, &error).isEmpty() && !error.isEmpty());
  CHECK(e.dependents(0).isEmpty());

  /* the options behind a letter of the macros */
  const Command *plot = cat.command("mbm_grdplot");
  n = first("mbm_grdplot -I g -MGLfx4/2 -MGQ100:GU -Mxx");
  CHECK(plot->optionOf(n.arguments[1])->display() == "-MGL" && plot->optionOf(n.arguments[2])->display() == "-M");
  CHECK(plot->optionOf(n.arguments[3])->display() == "-M");
  int found = 0;
  for (const Option &o : plot->sub_options)
    if (o.sub == "IT") {
      found++;
      CHECK(o.matches("raster image") && o.matches("-MIT") && !o.matches("raster xyz"));
      CHECK(commandText("p", {newArgument(o, "g", OptionStyle::Long)}) == "p -MITg");
    }
  CHECK(found == 1);
  for (const auto &v : {qMakePair("200", "200/200/meters"), qMakePair(" 0.5! ", "0.5/0.5/meters!"), qMakePair("50/50/m!", "50/50/m!"), qMakePair("200m", "200m"), qMakePair("200/100", "200/100"), qMakePair("$SIZE", "$SIZE"), qMakePair("", "")})
    CHECK(completeValue(*grid->option("spacing"), v.first) == v.second);
  CHECK(completeValue(*grid->option("algorithm"), "2") == "2");
  CHECK(grid->option("spacing")->display(OptionStyle::Long) == "--spacing" && grid->option("spacing")->display(OptionStyle::Short) == "-E");
  CHECK(grid->option("cube-order")->display(OptionStyle::Short) == "--cube-order"); // it has no letter

  /* values that the programs cannot read */
  auto wrong = [&cat](const QString &line) {
    const Workflow w = Workflow::fromText(line, cat);
    return w.problems(w.nodes().size() - 1).size();
  };
  for (const char *good : {"mbgrid -A2 -F5 -N -C4/2 -E50/50/meters! -R-120.5/-119/35:30/36:10:30 -Ox -W2.5 -T0.35", "mbgrid -E50", "mbgrid -E50/50m!",
                           "mbgrid -E.001/.001/degrees", "mbgrid -E50/0m!", "mbgrid -R1.5", "mbgrid -F9", "mbgrid -C5/", "mbgrid -Gg", "mbgrid -G=nf",
                           "mbgrid -R9W/8W/53N/54N", "mbgrid -B-1.5e3", "mbgrid \"-A 2\"", "mbmosaic -A4F -Yangles.dat -Y3", "mbclean -C4/2 -B10/6000",
                           "mblist -B2011/12/19/00/00/00 -OXYZ", "E=50\nmbgrid -E$E/$E", "mbgrid -E$E/$E -A$1 -F$(cat x) -F`cat x`", "mbprocess -C8", "ls -foo"})
    if (wrong(good) != 0) {
      printf("called wrong: %s\n", good);
      failures++;
    }
  for (const char *bad : {"mbgrid -Eabc", "mbgrid --spacing=abc", "mbgrid -E50/x/y/z", "mbgrid -E50,50", "mbgrid -A0", "mbgrid -A12", "mbgrid -Axyz", "mbgrid -F99",
                          "mbgrid -F0", "mbgrid -R1/2/3", "mbgrid -R1/2/3/x", "mbgrid -Rabc", "mbgrid -C4x", "mbgrid -C4/2/1", "mbgrid -P1.5", "mbgrid -Tx",
                          "mbgrid --foo=3", "mbgrid -A ''", "mbmosaic -A2", "E=abc\nmbgrid -E$E", "E=5\nF=$E/x9/\nmbgrid -E$F/2"})
    if (wrong(bad) != 1) {
      printf("not found: %s\n", bad);
      failures++;
    }
  {
    const Workflow w = Workflow::fromText("mbgrid -I a -Eabc -A2\n", cat);
    CHECK(w.problems(0).value(1).startsWith("--spacing: \"abc\" is not a cell size"));
  }

  /* input files that are not there: found, but not those that a step before may make */
  {
    QTemporaryDir dir;
    for (const char *name : {"datalist.mb-1", "a.mb59", "map.grd", "x y.grd"}) {
      QFile f(dir.filePath(name));
      CHECK(f.open(QIODevice::WriteOnly) && f.write("x") == 1);
    }
    auto missing = [&](const QString &text, int first = 0) {
      const Workflow w = Workflow::fromText(text, cat);
      return w.missingFiles(w.nodes().size() - 1, stepRange(first, w.nodes().size() - 1), dir.path());
    };
    for (const char *good :
         {"mbgrid -Idatalist.mb-1", "mbgrid", "mbprocess", "mbinfo -I a.mb59", "mbinfo -I *.mb59", "mbm_grdplot -Imap.grd", "mbm_grdplot -Imap.grd=nf",
          "mbm_grdplot -I'x y.grd'", "mbm_makedatalist -S.mb59", "mbm_makedatalist -S.mb59 -I.", "mbformat -I b.all", "mbgrid -H -Ib.mb-1", "mbinfo -I$1",
          "mbinfo -I $(ls)", "D=datalist\nmbgrid -I$D.mb-1", "bash -c 'mbinfo'", "mbm_grdplot -H",
          "mbgrid -Ob\nmbm_grdplot -Ib.grd", "mbgrid -Ob -M\nmbm_grdplot -Ib_sd.grd", "touch b.grd\nmbm_grdplot -Ib.grd", "cp map.grd b.grd\nmbm_grdplot -Ib.grd",
          "mytool\nmbm_grdplot -Ib.grd", "cd sub\nmbgrid -Ib.mb-1", "if true; then x; fi\nmbgrid -Ib.mb-1", "bash own.sh\nmbm_grdplot -Ib.grd",
          "mbinfo -I a.mb59 > b.txt\nmbm_xyplot -Ib.txt", "gmt grdmath map.grd 2 MUL = b.grd\nmbm_grdplot -Ib.grd", "B=b\ncp map.grd $B.grd\nmbm_grdplot -Ib.grd",
          "mbprocess\nmbinfo -I ap.mb59", "mbpreprocess --input=datalist.mb-1\nmbinfo -I b.mb59", "mbeditviz -Idatalist.mb-1\nmbm_grdplot -Ib.grd"})
      if (!missing(good).isEmpty()) {
        printf("called missing: %s: %s\n", good, qPrintable(missing(good).first()));
        failures++;
      }
    for (const char *bad :
         {"mbgrid -Ib.mb-1", "mbgrid -I datalistp.mb-1 -Oc", "mbinfo -I b.mb59", "mbm_grdplot -Ib.grd", "mbm_makedatalist -S.all", "mbm_makedatalist -S.mb59 -Inowhere",
          "bash b.cmd", "D=b\nmbgrid -I$D.mb-1", "echo b\nmbm_grdplot -Ib.grd", "rm b.grd\nmbm_grdplot -Ib.grd", "mbgrid -Oc\nmbm_grdplot -Ib.grd",
          "mbgrid -Oc\nmbm_grdplot -Icc.grd", "cp map.grd c.grd\nmbm_grdplot -Ib.grd", "mbmosaic -A4 -Nb.grd -Tb.grd", "mbprocess\nmbm_grdplot -Ib.grd"})
      if (missing(bad).size() != 1) {
        printf("not missed: %s (%d)\n", bad, int(missing(bad).size()));
        failures++;
      }
    /* the step that makes it is not run */
    CHECK(missing("mbgrid -Ob\nmbm_grdplot -Ib.grd", 1).value(0) == "grid b.grd is not there; step 1 makes it");
  }

  /* settings count from where they are set */
  Workflow v = Workflow::fromText("D=one\nmbgrid -O$D\nD=two\nmbgrid -O\"${D}_x\"\nmbgrid -O'$D'\n", cat);
  CHECK(v.nodes()[0].outputs[0].file == "one.grd");
  CHECK(v.nodes()[1].outputs[0].file == "two_x.grd");
  CHECK(v.nodes()[2].outputs[0].file == "$D.grd");
  CHECK(v.settings().size() == 2);

  /* a result with another name: the later steps that read it */
  auto follow = [&](const QString &text, int node, const QString &from, const QString &to, int count) {
    const Workflow old = Workflow::fromText(text, cat);
    const QStringList lines = text.split('\n');
    QStringList changed = lines;
    changed[node].replace(from, to);
    QStringList changes;
    const Edit e = Workflow::fromText(changed.join('\n'), cat).withNewNames(old, node, &changes);
    if (changes.size() != count)
      printf("%d changes instead of %d: %s\n", int(changes.size()), count, qPrintable(changes.join("; ")));
    CHECK(e.ok() && changes.size() == count && e.text.isEmpty() == (count == 0));
    return e.text;
  };
  CHECK(follow("mbgrid -Omap\nmbm_grdplot -Imap.grd -G2 -Oplot\nbash plot.cmd\n", 0, "map", "map_100m", 1) ==
        "mbgrid -Omap_100m\nmbm_grdplot -Imap_100m.grd -G2 -Oplot\nbash plot.cmd\n");
  CHECK(follow("mbgrid -Omap\nmbm_grdplot -Imap.grd -G2 -Oplot\nbash plot.cmd # draws\n", 1, "-Oplot", "-Opage", 1) ==
        "mbgrid -Omap\nmbm_grdplot -Imap.grd -G2 -Opage\nbash page.cmd # draws\n");
  /* a plot that is named after the grid, but not one that only starts with the same letters */
  CHECK(follow("mbgrid -Omap_200m\nmbm_grdplot -Imap_200m.grd -G2 -Omap_200m_plot\nbash map_200m_plot.cmd\n", 0, "200", "100", 2) ==
        "mbgrid -Omap_100m\nmbm_grdplot -Imap_100m.grd -G2 -Omap_100m_plot\nbash map_100m_plot.cmd\n");
  CHECK(follow("mbgrid -Omap\nmbm_grdplot -Imap.grd -G2 -Omaps\nbash maps.cmd\n", 0, "map", "new", 1) == "mbgrid -Onew\nmbm_grdplot -Inew.grd -G2 -Omaps\nbash maps.cmd\n");
  CHECK(follow("mbgrid -Omap\nmbm_grdplot -Imap.grd -G2 -Omap\nbash map.cmd\n", 0, "map", "new", 2) == "mbgrid -Onew\nmbm_grdplot -Inew.grd -G2 -Onew\nbash new.cmd\n");
  CHECK(follow("mbgrid -Omap\nmbm_grdplot -Imap.grd -G2 -Oplot_map\nbash plot_map.cmd\n", 0, "map", "new", 2) == "mbgrid -Onew\nmbm_grdplot -Inew.grd -G2 -Oplot_new\nbash plot_new.cmd\n");
  /* names made from the name that a step reads */
  CHECK(follow("mbgrid -Omap\nmbm_grdplot -Imap.grd -G2\nbash map.grd.cmd\n", 0, "map", "new", 2) == "mbgrid -Onew\nmbm_grdplot -Inew.grd -G2\nbash new.grd.cmd\n");
  /* only what reads this file, and only this name; a step before it stays */
  CHECK(follow("mbm_grdplot -Imap.grd -Oa\nmbgrid -Omap\ngmt grdmath \"map.grd\" bigmap.grd MUL = map.grd2\nmbgrid -Omap2\nmbm_grdplot -Imap2.grd -Ob\n", 1, "-Omap", "-Onew", 1) ==
        "mbm_grdplot -Imap.grd -Oa\nmbgrid -Onew\ngmt grdmath \"new.grd\" bigmap.grd MUL = map.grd2\nmbgrid -Omap2\nmbm_grdplot -Imap2.grd -Ob\n");
  follow("mbgrid -Omap\nmbm_grdplot -Imap.grd -Oplot\n", 0, "-Omap", "-Omap -C2", 0);
  /* from the second mbgrid on it is another file */
  CHECK(follow("mbgrid -Omap\nmbinfo -Ia.mb59\nmbgrid -Omap\nmbm_grdplot -Imap.grd -Oplot\n", 0, "map", "new", 0).isEmpty());
  CHECK(follow("mbm_makedatalist -S.mb59 -Oa.mb-1\nmbdatalist --input=a.mb-1 --datalistp\nfor f in $(cat ./a.mb-1); do echo $f; done\n", 0, "a.mb-1", "b.mb-1", 2) ==
        "mbm_makedatalist -S.mb59 -Ob.mb-1\nmbdatalist --input=b.mb-1 --datalistp\nfor f in $(cat ./b.mb-1); do echo $f; done\n");
  follow("mbgrid -Omap\n#off# mbm_grdplot -Imap.grd -Oplot\n", 0, "map", "new", 0);

  /* positions follow the command when the script changes */
  Workflow a = Workflow::fromText("mbprocess\nmbgrid -Oa\n", cat);
  a.setPosition(0, {1, 2});
  a.setPosition(1, {3, 4});
  Workflow b = Workflow::fromText("mbdatalist -Z\nmbgrid -Oa\nmbprocess\n", cat);
  CHECK(b.applyLayout(a.layoutJson()));
  CHECK(!b.nodes()[0].placed && b.nodes()[1].position == QPointF(3, 4) && b.nodes()[2].position == QPointF(1, 2));
  CHECK(!b.applyLayout("{}"));

  zones(cat);
  survey();

  printf("%d failures\n", failures);
  return failures != 0;
}
