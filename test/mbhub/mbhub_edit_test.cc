/*--------------------------------------------------------------------
 *    The MB-system:  mbhub_edit_test.cc  26/12/2026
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
/* Adding, removing, moving and connecting steps: only the lines concerned may change. */
#include <algorithm>
#include <cstdio>

#include <QCoreApplication>
#include <QFile>
#include <QProcess>
#include <QRegularExpression>

#include "hub_workflow.h"

static int failures = 0;
#define CHECK(x)                                                                                                                 \
  do {                                                                                                                           \
    if (!(x)) {                                                                                                                  \
      printf("line %d failed: %s\n", __LINE__, #x);                                                                              \
      failures++;                                                                                                                \
    }                                                                                                                            \
  } while (0)
#define SAME(a, b)                                                                                                               \
  do {                                                                                                                           \
    const QString x = (a), y = (b);                                                                                              \
    if (x != y) {                                                                                                                \
      printf("line %d:\n--- is\n%s\n--- should be\n%s\n", __LINE__, qPrintable(x), qPrintable(y));                               \
      failures++;                                                                                                                \
    }                                                                                                                            \
  } while (0)

using namespace hub;

static Catalog cat;

static Workflow read(const QString &t) { return Workflow::fromText(t, cat); }

static QStringList lines(const QString &t) {
  QStringList l;
  for (const QString &x : t.split(QRegularExpression("[\n;]")))
    if (!x.trimmed().isEmpty())
      l << x.trimmed();
  std::sort(l.begin(), l.end());
  return l;
}

static QString step(const Workflow &w, int i) { return w.script().statements[w.nodes()[i].statement].text; }

static bool wired(const Workflow &w, int from, int to) {
  for (const Wire &x : w.wires())
    if (!x.isOrder() && x.from == from && x.to == to)
      return true;
  return false;
}

/* switched off and on again */
static void offAndOn() {
  const QString t = "#!/bin/bash\n# grid it\nmbgrid -I a.mb-1 \\\n  -O g # note\nmbm_grdplot -I g.grd -O p\necho a; echo b\n";
  const Workflow w = read(t);
  CHECK(wired(w, 0, 1));
  const Edit e = w.switchSteps({0}, false);
  SAME(e.text, "#!/bin/bash\n# grid it\n#off# mbgrid -I a.mb-1 \\\n#off#   -O g # note\nmbm_grdplot -I g.grd -O p\necho a; echo b\n");
  const Workflow o = read(e.text);
  CHECK(o.nodes().size() == 4 && o.nodes()[0].off && !o.nodes()[1].off && !wired(o, 0, 1) && o.dependents(0).isEmpty());
  CHECK(o.nodes()[0].command == "mbgrid" && o.nodes()[0].outputs.first().file == "g.grd" && !o.nodes()[1].inputs.first().linked);
  SAME(o.switchSteps({0}, true).text, t);
  SAME(o.rebuiltText().section('\n', 2, 2).left(12), "#off# mbgrid");
  /* it can be changed, moved and doubled while it is off */
  CHECK(read(o.replaceStep(0, "mbgrid -O h").text).nodes()[0].off && read(o.moveStep(0, 1).text).nodes()[1].off);
  CHECK(read(o.insertStep(0, o.script().statements[0].written()).text).nodes()[1].off);
  QString error;
  CHECK(read(o.textWithArguments(0, {}, &error)).nodes()[0].off);
  /* two on one line get lines of their own */
  SAME(w.switchSteps({2}, false).text.section('\n', 5), "#off# echo a\n echo b\n");
  SAME(w.switchSteps({3}, false).text.section('\n', 5), "echo a\n#off# echo b\n");
  /* several, also next to each other */
  const Workflow all = read(w.switchSteps({0, 1, 2, 3}, false).text);
  CHECK(all.nodes().size() == 4);
  for (const Node &n : all.nodes())
    CHECK(n.off);
  for (const Wire &x : all.wires())
    CHECK(!x.isOrder());
  /* other comments stay comments, and a setting cannot be switched off */
  CHECK(read("# mbinfo\n#off mbinfo\n #off# mbinfo\n#off# A=5\n#off# # x\nmbinfo\n").nodes().size() == 1);
  CHECK(read("#off# if true; then\n#off#   echo a\n#off# fi\nmbinfo\n").nodes().size() == 2);
  CHECK(read("if true; then\n#off# echo a\necho b\nfi\n").nodes().size() == 1);
}

/* every step of a script moved, removed and doubled */
static void every(const QString &name, const QString &text) {
  const Workflow w = read(text);
  const int n = w.nodes().size();
  int moved = 0, refused = 0;
  for (int i = 0; i < n; i++) {
    const Edit off = w.switchSteps({i}, false);
    CHECK(off.ok());
    if (off.ok()) {
      const Workflow o = read(off.text);
      CHECK(o.nodes().size() == n && o.text() == off.text);
      for (int k = 0; k < n; k++)
        CHECK(step(o, k) == step(w, k) && o.nodes()[k].off == (k == i));
      const Edit on = o.switchSteps({i}, true);
      CHECK(on.ok() && lines(on.text) == lines(text));
      /* bash finds the script as good as before */
      QProcess bash;
      bash.start("bash", {"-n"});
      bash.write(off.text.toUtf8());
      bash.closeWriteChannel();
      CHECK(bash.waitForFinished() && bash.exitCode() == 0);
    }
    for (int to : {i - 1, i + 1, 0, n - 1}) {
      const Edit e = w.moveStep(i, to);
      if (!e.ok()) {
        refused++;
        CHECK(e.text.isEmpty());
        continue;
      }
      moved++;
      const Workflow m = read(e.text);
      CHECK(m.nodes().size() == n && e.from.size() == n && e.from[to] == i && lines(e.text) == lines(text));
      for (int k = 0; k < n; k++)
        CHECK(step(m, k) == step(w, e.from[k]));
      if (qAbs(to - i) == 1) { // and back
        const Edit back = m.moveStep(to, i);
        if (back.ok()) { // a comment block may have found another step meanwhile
          const Workflow b = read(back.text);
          CHECK(lines(back.text) == lines(text) && b.nodes().size() == n);
          for (int k = 0; k < n; k++)
            CHECK(step(b, k) == step(w, k));
        }
      }
    }
    const Edit gone = w.removeStep(i);
    CHECK(gone.ok() && gone.from.size() == n - 1 && !gone.from.contains(i));
    for (const QString &l : lines(text)) // every comment stays
      CHECK(!l.startsWith('#') || gone.text.contains(l));
    const Edit twice = w.insertStep(i, step(w, i));
    CHECK(twice.ok() && twice.from.size() == n + 1 && twice.from[i + 1] == -1);
    if (twice.ok())
      CHECK(lines(read(twice.text).removeStep(i + 1).text) == lines(text));
    const Edit above = w.insertBefore(i, "pwd");
    CHECK(above.ok() && above.from.size() == n + 1 && above.from[i] == -1 && (i == 0 || above.from[i - 1] == i - 1));
    if (above.ok()) {
      const Workflow more = read(above.text);
      CHECK(more.zoneOf(i) == w.zoneOf(i) && lines(more.removeStep(i).text) == lines(text));
    }
    const Edit same = w.replaceStep(i, step(w, i));
    SAME(same.text, text);
  }
  printf("%s: %d steps, %d moves, %d refused\n", qPrintable(name), n, moved, refused);
}

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  CHECK(cat.load());
  QString chapter;
  offAndOn();
  for (int i = 1; i < argc; i++) {
    QFile f(argv[i]);
    CHECK(f.open(QIODevice::ReadOnly));
    const QString t = QString::fromUtf8(f.readAll());
    if (QString(argv[i]).endsWith("chapter1.txt"))
      chapter = t;
    every(QString(argv[i]).section('/', -1), t);
  }

  /* a comment moves with its step, the head of the file stays */
  const QString t = "#!/bin/bash\n# my script\n\n# first\nls a # one\n\n#\n# second\n#\nls \\\n  b\nls c";
  every("small", t);
  Workflow w = read(t);
  SAME(w.moveStep(0, 1).text, "#!/bin/bash\n# my script\n\n#\n# second\n#\nls \\\n  b\n\n# first\nls a # one\nls c");
  SAME(w.moveStep(1, 2).text, "#!/bin/bash\n# my script\n\n# first\nls a # one\n\nls c\n#\n# second\n#\nls \\\n  b");
  SAME(w.removeStep(0).text, "#!/bin/bash\n# my script\n\n# first\n\n#\n# second\n#\nls \\\n  b\nls c");
  SAME(w.insertStep(-1, "pwd").text, "#!/bin/bash\n# my script\n\npwd\n# first\nls a # one\n\n#\n# second\n#\nls \\\n  b\nls c");
  SAME(w.insertStep(2, "pwd").text, t + "\npwd\n");
  SAME(w.insertBefore(0, "pwd").text, "#!/bin/bash\n# my script\n\npwd\n# first\nls a # one\n\n#\n# second\n#\nls \\\n  b\nls c");
  SAME(w.insertBefore(1, "# new\npwd").text, "#!/bin/bash\n# my script\n\n# first\nls a # one\n\n# new\npwd\n#\n# second\n#\nls \\\n  b\nls c");
  /* below the settings, in the zone of the step, and on one line with others */
  SAME(read("#!/bin/bash\nA=1\n#zone# One\nls $A\n#zone# Two\nls b\n").insertBefore(0, "echo $A").text, "#!/bin/bash\nA=1\n#zone# One\necho $A\nls $A\n#zone# Two\nls b\n");
  SAME(read("#zone# One\nls a\n#zone# Two\nls b\n").insertBefore(1, "pwd").text, "#zone# One\nls a\n#zone# Two\npwd\nls b\n");
  SAME(read("ls a; ls b\n").insertBefore(1, "pwd").text, "ls a; pwd\nls b\n");
  CHECK(w.insertBefore(1, "pwd").from == QVector<int>({0, -1, 1, 2}) && !w.insertBefore(0, "# only a comment").ok());
  SAME(w.insertStep(0, "# new\npwd; ls d").text, QString(t).replace("# one\n", "# one\n# new\npwd; ls d\n"));
  SAME(read("").insertStep(-1, "pwd").text, "pwd\n");
  SAME(read("#!/bin/bash\n").insertStep(-1, "pwd").text, "#!/bin/bash\npwd\n");
  SAME(read("A=1\n").insertStep(-1, "echo $A").text, "A=1\necho $A\n");
  CHECK(!w.insertStep(0, "# only a comment").ok() && !w.insertStep(0, "  ").ok() && !w.replaceStep(0, "").ok());
  CHECK(!w.moveStep(0, -1).ok() && !w.moveStep(2, 3).ok());

  SAME(read("#-----\n# Part\n#-----\nls a\n# b\nls b\n").moveStep(0, 1).text, "#-----\n# Part\n#-----\n# b\nls b\nls a\n");

  /* several commands on a line, in the background, here-documents */
  every("line", "ls a; ls b; ls c # end\nls d &\nls e\n");
  every("here", "cat <<EOF\nls x\nEOF\nls a\nif true; then\n  ls b\nfi\nls c\n");
  SAME(read("ls a; ls b\n").moveStep(0, 1).text, "ls b; ls a\n");
  SAME(read("ls a; ls b\n").insertStep(0, "pwd").text, "ls a; pwd\n ls b\n");
  CHECK(read(read("ls a & ls b\n").moveStep(0, 1).text).nodes().size() == 2);
  w = read("ls a\nls b\n");
  SAME(w.insertStep(0, "for i in 1 2; do\n  echo $i\ndone").text, "ls a\nfor i in 1 2; do\n  echo $i\ndone\nls b\n");
  for (const char *open : {"if true", "echo \"a", "(ls", "cat <<EOF\nx", "ls |", "ls \\"}) { // would swallow the next step
    const Edit e = w.insertStep(0, open);
    CHECK(!e.ok() || step(read(e.text), int(e.from.size()) - 1) == "ls b");
    CHECK(!w.replaceStep(0, open).ok() || step(read(w.replaceStep(0, open).text), 1) == "ls b");
  }

  /* settings */
  w = read("A=1\nls x\nA=2\necho $A\nls y\n");
  CHECK(!w.moveStep(1, 0).ok() && w.moveStep(1, 2).ok()); // $A would be 1
  SAME(w.moveStep(0, 1).text, "A=1\nA=2\necho $A\nls x\nls y\n");

  /* files */
  w = read("mbdatalist -Z\nmbprocess\n");
  SAME(w.newStep("mbgrid", OptionStyle::Short), "mbgrid -A2 -Obathymetry");
  SAME(w.newStep("mbgrid", OptionStyle::Both), "mbgrid --data-type=2 --output=bathymetry");
  SAME(read("mbgrid -Obathymetry\nmbgrid -Obathymetry_2\n").newStep("mbgrid", OptionStyle::Short), "mbgrid -A2 -Obathymetry_3");
  SAME(read("mbm_makedatalist -S.all\n").newStep("mbm_makedatalist", OptionStyle::Short), "mbm_makedatalist -S.all -Odatalist_2.mb-1");
  SAME(w.newStep("mbinfo", OptionStyle::Short), "mbinfo");
  Edit e = joinEdits(w.insertStep(1, "mbgrid -Ob"), read(w.insertStep(1, "mbgrid -Ob").text).connect(1, -1, 2, -1, OptionStyle::Short));
  SAME(e.text, "mbdatalist -Z\nmbprocess\nmbgrid -Ob -Idatalistp.mb-1\n"); // the files through their datalist
  CHECK((e.from == QVector<int>{0, 1, -1}) && wired(read(e.text), 1, 2) && wired(read(e.text), 0, 2));

  if (!chapter.isEmpty()) {
    w = read(chapter);
    e = w.connect(7, 0, 9, -1, OptionStyle::Long); // plot the amplitude grid instead
    SAME(e.text, QString(chapter).replace("mbm_grdplot -G2 -I Meteor_M86-1C_75m_bathy_F5.grd", "mbm_grdplot -G2 -I Meteor_M86-1C_75m_amplitude_F1.grd"));
    CHECK(wired(read(e.text), 7, 9) && !wired(read(e.text), 6, 9));
    CHECK(!w.connect(6, 0, 9, -1, OptionStyle::Long).ok()); // connected already
    CHECK(!w.connect(6, 0, 5, -1, OptionStyle::Long).ok()); // a grid for mbprocess
    CHECK(!w.connect(6, 0, 6, -1, OptionStyle::Long).ok() && !w.connect(10, -1, 9, -1, OptionStyle::Long).ok());
    for (int i = 0; i < w.wires().size(); i++) {
      const Edit d = w.disconnect(w.wires()[i]);
      if (d.ok()) {
        const Wire x = w.wires()[i];
        const Workflow after = read(d.text);
        bool still = false;
        for (const Wire &y : after.wires())
          still = still || (y.from == x.from && y.from_pin == x.from_pin && y.to == x.to && y.to_pin == x.to_pin);
        CHECK(!still && !x.isOrder());
        /* and connected again */
        CHECK(wired(read(after.connect(x.from, x.from_pin, x.to, x.to_pin, OptionStyle::Short).text), x.from, x.to));
      }
    }
  }
  /* nothing set: the input is shown to be connected */
  w = read("mbmakeplatform --output=p.plf\nmbpreprocess\n");
  CHECK(w.nodes()[1].inputs.size() == 2 && w.nodes()[1].inputs[0].file.isEmpty() && w.nodes()[1].inputs[1].file.isEmpty() && w.nodes()[0].inputs.size() == 1);
  SAME(w.connect(0, 0, 1, 1, OptionStyle::Both).text, "mbmakeplatform --output=p.plf\nmbpreprocess --platform-file=p.plf\n");
  /* a setting in the name stays a setting */
  w = read("N=a\nmbgrid -O${N}_1\nmbm_grdplot -Ix.grd\n");
  SAME(w.connect(0, -1, 1, -1, OptionStyle::Short).text, "N=a\nmbgrid -O${N}_1\nmbm_grdplot -I${N}_1.grd\n");
  w = read("N=a\nmbgrid -O$N\nN=b\nmbm_grdplot -Ix.grd\n"); // but not with another value
  SAME(w.connect(0, -1, 1, -1, OptionStyle::Short).text, "N=a\nmbgrid -O$N\nN=b\nmbm_grdplot -Ia.grd\n");
  w = read("mbgrid -O \"a b\"\nmbm_grdplot\nbash x\n");
  e = w.connect(0, -1, 1, -1, OptionStyle::Short);
  SAME(e.text, "mbgrid -O \"a b\"\nmbm_grdplot -I\"a b.grd\"\nbash x\n");
  /* the step that reads runs first: it is moved, with its comment */
  w = read("# plot\nmbm_grdplot -Ix.grd\nls\nmbgrid -Og\nls b\n");
  e = w.connect(2, 0, 0, 0, OptionStyle::Short);
  SAME(e.text, "ls\nmbgrid -Og\n# plot\nmbm_grdplot -Ig.grd\nls b\n");
  CHECK((e.from == QVector<int>{1, 2, 0, 3}));
  w = read("mbm_makedatalist -S.all\nmbpreprocess\nmbm_makedatalist -S.mb59 -Ob.mb-1\n");
  CHECK(!w.connect(2, 0, 0, 0, OptionStyle::Short).ok()); // kinds do not fit

  /* bash agrees that the changed scripts are correct */
  if (!chapter.isEmpty()) {
    w = read(chapter);
    for (int i = 0; i + 1 < w.nodes().size(); i++) {
      QProcess p;
      p.start("bash", {"-n"});
      p.write(w.moveStep(i, i + 1).text.toUtf8());
      p.closeWriteChannel();
      CHECK(p.waitForFinished() && p.exitCode() == 0);
    }
  }
  printf("%d failures\n", failures);
  return failures != 0;
}
