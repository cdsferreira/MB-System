/*--------------------------------------------------------------------
 *    The MB-system:  mbhub_template_test.cc  26/12/2026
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
/* The templates: complete, filled in correctly, refused with values that cannot be used, and offered in the window. */
#include <cstdio>
#include <cstdlib>

#include <QApplication>
#include <QAction>
#include <QMessageBox>
#include <QDir>
#include <QDockWidget>
#include <QFileInfo>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRegularExpression>
#include <QFile>
#include <QPlainTextEdit>
#include <QTemporaryDir>
#include <QTimer>

#include "hub_start.h"
#include "hub_template_dialog.h"
#include "hub_widget.h"
#include "hub_window.h"

static int failures = 0;
#define CHECK(x)                                                                                                                 \
  do {                                                                                                                           \
    if (!(x)) {                                                                                                                  \
      printf("line %d failed: %s\n", __LINE__, #x);                                                                              \
      failures++;                                                                                                                \
    }                                                                                                                            \
  } while (0)

using Values = QHash<QString, QString>;

int main(int argc, char **argv) {
  QApplication app(argc, argv);
  QTemporaryDir own_settings;
  if (qEnvironmentVariableIsEmpty("MBHUB_SETTINGS")) // not those of the person who runs it
    qputenv("MBHUB_SETTINGS", (own_settings.path() + "/settings.ini").toLocal8Bit());
  QTimer::singleShot(30000, [] {
    printf("no end after 30 s\n");
    fflush(stdout);
    _Exit(2);
  });
  QTemporaryDir home;
  const QString own = home.filePath("a folder/templates");
  qputenv("MBHUB_TEMPLATES", own.toLocal8Bit());
  const QVector<hub::Template> list = hub::loadTemplates();
  CHECK(hub::ownTemplateFolder() == own && !QFile::exists(own)); // looking makes no folder
  CHECK(list.size() == 8);
  auto fill = [&list](const QString &name, const Values &values) {
    for (const hub::Template &t : list)
      if (t.name == name) {
        QString error;
        const QString text = t.fill(values, &error);
        CHECK(text.isEmpty() != error.isEmpty());
        return text;
      }
    CHECK(false);
    return QString();
  };

  hub::Catalog catalog;
  CHECK(catalog.load());
  hub::HubWidget hub;
  for (const hub::Template &t : list) {
    QString error;
    const QString text = t.fill({}, &error);
    CHECK(t.problem().isEmpty() && t.path.isEmpty() && t.built_in);
    CHECK(!t.title.isEmpty() && !t.about.isEmpty() && !t.fields.isEmpty());
    CHECK(text.startsWith("#!/bin/bash\n") && error.isEmpty());
    CHECK(!text.contains(QRegularExpression("@|\\[\\[|\\]\\]")));
    CHECK(text.count("\nmbm_makedatalist ") == text.count(QRegularExpression("\nmbm_makedatalist .* -P "))); // no processed files in a list
    for (const hub::TemplateField &f : t.fields)
      CHECK(t.body.contains('@' + f.key) && !f.question.isEmpty());
    hub.newScript(text);
    CHECK(hub.isModified() && hub.workflow().text() == text);
    int known = 0;
    for (const hub::Node &n : hub.workflow().nodes()) {
      known += catalog.command(n.command) != nullptr;
      for (const hub::Argument &x : n.arguments)
        if (x.unknown) {
          printf("%s: %s: an option that the command does not have: %s\n", qPrintable(t.name), qPrintable(n.command), qPrintable(x.value.value));
          failures++;
        }
    }
    CHECK(known >= 3);
  }
  hub.newScript();
  CHECK(!hub.isModified());

  CHECK(!fill("bathymetry_all", {}).contains("spacing"));
  CHECK(fill("bathymetry_all", {{"SPACING", "75"}}).contains("--data-type=2 --spacing=75/75/meters --output=bathymetry\n"));
  CHECK(fill("bathymetry_all", {{"SUFFIX", ".mb59"}}).contains("mbm_makedatalist -Sr.mb59 "));
  CHECK(fill("edit_and_regrid", {{"DATALIST", "day/lines.mb-1"}}).contains("--input=day/linesp.mb-1 "));
  for (const char *bad : {"", "two words", "$(ls)", "`ls`", "a;ls", "-x", "a|b", "a'b", "a\nb", "a>b", "*", "datalist", "datalistp"})
    CHECK(fill("bathymetry_all", {{"MAP", bad}}).isEmpty());
  for (const char *bad : {"0", "-5", "ten", "5;ls", "1e3"})
    CHECK(fill("bathymetry_all", {{"SPACING", bad}}).isEmpty());
  CHECK(fill("bathymetry_all", {{"SUFFIX", "all"}}).isEmpty());
  CHECK(fill("edit_and_regrid", {{"DATALIST", "line.mb59"}}).isEmpty());
  CHECK(fill("bathymetry_all", {{"MAP", QString::fromUtf8("Wei\xc3\x9f_1")}}).contains(QString::fromUtf8("--output=Wei\xc3\x9f_1")));

  hub::TemplateDialog dialog;
  auto *titles = dialog.findChild<QListWidget *>();
  CHECK(titles->count() == 8);
  for (int i = 0; i < titles->count(); i++)
    titles->setCurrentRow(i);
  for (int i = 0; i < titles->count(); i++)
    if (list[i].name == "bathymetry_all")
      titles->setCurrentRow(i);
  dialog.show();
  auto field = [&dialog](const char *name) {
    for (QLineEdit *e : dialog.findChildren<QLineEdit *>())
      if (e->accessibleName() == name)
        return e;
    return static_cast<QLineEdit *>(nullptr);
  };
  CHECK(field("MAP") && field("SPACING") && field("SUFFIX"));
  auto *create = dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
  field("MAP")->setText("two words");
  create->click();
  CHECK(dialog.isVisible() && dialog.script().isEmpty());
  field("MAP")->setText("chart");
  create->click();
  CHECK(!dialog.isVisible() && dialog.script().contains("--output=chart\n"));

  /* own templates */
  auto find = [](const QString &name) {
    for (const hub::Template &t : hub::loadTemplates())
      if (t.name == name)
        return t;
    return hub::Template();
  };
  QString error;
  const QString mine = "#!/bin/bash\r\n#: title: My map\r\n#: ask: SIZE? | Cell | 50 | number\r\nmbgrid -I a.mb-1[[ -E@SIZE@/@SIZE@]] -Oz\r\necho a@b.de\r\n";
  CHECK(hub::saveTemplate("mine", mine, false, &error));
  CHECK(!hub::saveTemplate("mine", mine, false, &error) && hub::saveTemplate("mine", mine, true, &error));
  for (const char *bad : {"", "../x", "a b", "-x", ".x", "a/b"})
    CHECK(!hub::saveTemplate(bad, mine, true, &error));
  hub::Template t = find("mine");
  CHECK(t.title == "My map" && !t.path.isEmpty() && !t.built_in && t.problem().isEmpty());
  CHECK(t.fill({}, &error) == "#!/bin/bash\nmbgrid -I a.mb-1 -E50/50 -Oz\necho a@b.de\n");
  CHECK(t.fill({{"SIZE", ""}}, &error) == "#!/bin/bash\nmbgrid -I a.mb-1 -Oz\necho a@b.de\n");
  CHECK(hub::saveTemplate("tides", "#: title: Our tides\nmbotps -I a.mb-1\n", false, &error)); // in place of the built-in one
  CHECK(hub::loadTemplates().size() == 9 && find("tides").title == "Our tides" && find("tides").built_in);
  const char *wrong[][2] = {{"#: ask: A | q\necho\n", "not in the script"}, {"echo @MAP@\n", "no ask line"}, {"#: ask: A B | q\necho\n", "not a name"},
                            {"#: ask: AB | q\n#: ask: AB | q\necho @AB@\n", "twice"}, {"#: ask: AB | q | 1 | numbr\necho @AB@\n", "numbr"},
                            {"#: titel: x\necho\n", "titel"}, {"#: ask: AB\necho @AB:proces@ @AB@\n", "proces"}, {"#: title: x\n", "no commands"}, {"", "no commands"}};
  for (const auto &w : wrong) {
    const hub::Template b = hub::readTemplate("b", w[0]);
    CHECK(b.problem().contains(w[1]) && b.fill({}, &error).isEmpty() && error.contains(w[1]));
  }
  CHECK(hub::saveTemplate("broken", "echo @MAP@\n", false, &error));

  /* the same in the window: the broken one is shown with its mistake, and corrected */
  {
    hub::TemplateDialog d;
    auto *l = d.findChild<QListWidget *>();
    CHECK(l->count() == 10);
    auto button = [&d](const char *text) {
      for (QPushButton *b : d.findChildren<QPushButton *>())
        if (b->text() == text)
          return b;
      return static_cast<QPushButton *>(nullptr);
    };
    for (int i = 0; i < l->count(); i++)
      if (l->item(i)->text().startsWith("broken"))
        l->setCurrentRow(i);
    CHECK(l->currentItem()->text() == "broken  (own)" && !button("Create Script")->isEnabled() && button("Delete...")->isEnabled());
    QTimer::singleShot(0, [&] {
      auto *e = qobject_cast<hub::TemplateEditor *>(QApplication::activeModalWidget());
      CHECK(e);
      if (!e)
        return;
      e->accept(); // refused
      CHECK(e->isVisible());
      e->findChild<QPlainTextEdit *>()->setPlainText("#: ask: MAP | Name | z\necho @MAP@");
      e->findChild<QLineEdit *>()->setText("Mine"); // a name that is taken
      e->accept();
      CHECK(e->isVisible());
      e->findChild<QLineEdit *>()->setText("broken");
      e->accept();
      CHECK(!e->isVisible());
    });
    button("Edit...")->click();
    CHECK(l->currentItem()->text() == "broken  (own)" && button("Create Script")->isEnabled());
    CHECK(find("broken").body == "echo @MAP@\n");
    for (int i = 0; i < l->count(); i++)
      if (l->item(i)->text().startsWith("Our tides"))
        l->setCurrentRow(i);
    CHECK(button("Use Original..."));
    for (int i = 0; i < l->count(); i++)
      if (l->item(i)->text() == "Backscatter mosaic")
        l->setCurrentRow(i);
    CHECK(!button("Delete...")->isEnabled());
  }

  /* the start page: what a folder holds, and what can start with it */
  {
    QTemporaryDir data;
    const QString d = data.path();
    auto put = [&d](const QString &name, const QByteArray &text = "x") {
      QDir().mkpath(QFileInfo(d + '/' + name).path());
      QFile f(d + '/' + name);
      CHECK(f.open(QIODevice::WriteOnly) && f.write(text) == text.size());
    };
    auto names = [](const QVector<hub::Offer> &l) {
      QStringList n;
      for (const hub::Offer &o : l)
        n << o.form.name;
      return n.join(' ');
    };
    auto offers = [&](const QString &folder) { return hub::findOffers(hub::lookAtFolder(d + '/' + folder), list); };
    put("raw/a.all"), put("raw/b.all"), put("raw/c.kmall"), put("raw/a.wcd"), put("raw/notes.txt");
    QVector<hub::Offer> o = offers("raw");
    CHECK(names(o) == "bathymetry_all bathymetry_kmall" && o[0].values["SUFFIX"] == ".all" && o[0].about == "2 .all files");
    CHECK(hub::describe(hub::lookAtFolder(d + "/raw")).first() == "2 .all files (Kongsberg)");
    put("upper/A.ALL");
    o = offers("upper");
    CHECK(names(o) == "bathymetry_all" && o[0].values["SUFFIX"] == ".ALL");
    put("sub/line.sgy");
    CHECK(names(offers("sub")) == "subbottom_section" && offers("sub")[0].values["FILE"] == "line.sgy");
    /* a sonar without a template */
    put("other/a.s7k");
    CHECK(offers("other").isEmpty() && hub::lookAtFolder(d + "/other").raw.size() == 1);
    /* preprocessed files without a datalist: the script makes it, without what mbprocess made */
    put("loose/a.mb59"), put("loose/ap.mb59"), put("loose/ship.mb59");
    o = offers("loose");
    CHECK(names(o) == "survey_overview backscatter_mosaic edit_and_regrid tides" && o[0].about == "2 .mb59 files");
    QString error;
    const QString text = hub::offeredScript(o[0], o[0].form.fill(o[0].values, &error));
    CHECK(text.startsWith("#!/bin/bash\n# Lists the swath files\nmbm_makedatalist -S.mb59 -Odatalist.mb-1\nmbinfo --input=datalist.mb-1"));
    /* the processed files of an earlier run are left out, but not files with such a name from the ship */
    put("twice/a.mb59"), put("twice/ap.mb59");
    o = offers("twice");
    CHECK(hub::offeredScript(o[0], "#!/bin/bash\nls\n") == "#!/bin/bash\n# Lists the swath files\nmbm_makedatalist -S.mb59 -P -Odatalist.mb-1\nls\n");
    for (const char *name : {"raw/a.all", "ship/01_ship.all"}) {
      put(name);
      o = offers(QString(name).section('/', 0, 0));
      const QString script = hub::offeredScript(o[0], o[0].form.fill(o[0].values, &error));
      CHECK(script.contains("mbm_makedatalist -S.mb59 -P -Odatalist.mb-1\n") == (name[0] == 'r'));
      CHECK(script.contains("mbm_makedatalist -S.mb59 -Odatalist.mb-1\n") == (name[0] == 's') && script.contains("-P") == (name[0] == 'r'));
    }
    CHECK(fill("bathymetry_kmall", {}).contains("mbm_makedatalist -S.mb261 -P -O"));
    /* a datalist, and the one of its processed files; those of grids do not count */
    put("survey/one/a.mb59"), put("survey/datalist.mb-1", "one/a.mb59 59\n"), put("survey/map.grd"), put("survey/map.mb-1", "one/a.mb59 59\n");
    CHECK(!names(offers("survey")).contains("export"));
    put("survey/datalistp.mb-1", "$PROCESSED\ndatalist.mb-1 -1\n"), put("survey/more.all");
    o = offers("survey");
    CHECK(names(o) == "survey_overview backscatter_mosaic edit_and_regrid export_other_programs tides bathymetry_all");
    CHECK(o[3].values["DATALIST"] == "datalistp.mb-1" && o[0].values["DATALIST"] == "datalist.mb-1" && o[0].first_step.isEmpty());
    CHECK(hub::lookAtFolder(d + "/survey").below.value(0).suffix == "one");
    /* a datalist of raw files is not for templates that need preprocessed ones */
    put("list/a.all"), put("list/datalist.mb-1", "a.all 58\n");
    CHECK(names(offers("list")) == "bathymetry_all survey_overview");
    /* datalists that name themselves or files that are not there */
    put("loop/datalist.mb-1", "datalist.mb-1 -1\n");
    CHECK(offers("loop").isEmpty() && offers("not there").isEmpty() && !hub::lookAtFolder(d + "/not there").there);
    CHECK(!hub::readTemplate("x", "#: fits: all\necho").problem().isEmpty());

    /* the window */
    qputenv("MBHUB_SETTINGS", (d + "/settings.ini").toLocal8Bit());
    hub::HubWindow w;
    w.show();
    hub::StartPage *p = w.start();
    auto look = [&] {
      while (p->isLooking())
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 20);
      QCoreApplication::processEvents();
    };
    auto shown = [&w](const char *dock) { return w.findChild<QDockWidget *>(dock)->isVisible(); };
    CHECK(w.isAtStart() && !shown("survey") && !shown("map") && !w.hub()->isVisible());
    {
      const QString before = QDir::currentPath();
      CHECK(QDir::setCurrent(d + "/raw") && QFileInfo(hub::StartPage::firstFolder()) == QFileInfo(d + "/raw"));
      CHECK(QDir::setCurrent(QDir::rootPath()) && hub::StartPage::firstFolder() == QDir::homePath());
      QDir::setCurrent(before);
    }
    w.showStart(d + "/raw");
    look();
    CHECK(p->offers().size() == 2);
    QTimer::singleShot(100, [] {
      auto *t = qobject_cast<hub::TemplateDialog *>(QApplication::activeModalWidget());
      CHECK(t && !t->findChild<QListWidget *>()->isVisible());
      if (t)
        t->accept();
    });
    p->findChild<QPushButton *>("bathymetry_all")->click();
    CHECK(!w.isAtStart() && shown("survey") && shown("map") && w.hub()->folder() == QDir::cleanPath(QFileInfo(d + "/raw").absoluteFilePath()));
    CHECK(w.hub()->isModified() && w.hub()->workflow().text().contains("mbm_makedatalist -S.all -P -Odatalist_raw.mb-1"));
    CHECK(w.hub()->saveScript(d + "/raw/map.sh", &error) && w.open(d + "/raw/map.sh"));
    /* back, with the script in the list, and to the script again */
    w.showStart();
    look();
    auto *recent = p->findChild<QListWidget *>();
    CHECK(w.isAtStart() && recent->count() == 1 && recent->item(0)->text().startsWith("map.sh\n"));
    emit p->backWanted();
    CHECK(!w.isAtStart() && shown("map"));
    /* a script that was taken away is not offered */
    QFile::remove(d + "/raw/map.sh");
    w.showStart(d);
    CHECK(recent->count() == 0);
    look();
    CHECK(p->offers().isEmpty() && p->findChildren<QPushButton *>("below").size() == int(p->folder().below.size()) && p->folder().below.size() == 9);
    /* what the new script would write over */
    put("survey/bathymetry_edited.grd");
    o = offers("survey");
    hub::TemplateDialog form(o[2], d + "/survey");
    QLabel *over = nullptr;
    for (QLabel *l : form.findChildren<QLabel *>())
      if (l->accessibleName() == "Files written over")
        over = l;
    CHECK(over && over->text().contains("bathymetry_edited.grd"));
    for (QLineEdit *e : form.findChildren<QLineEdit *>())
      if (e->accessibleName() == "MAP")
        e->setText("another");
    CHECK(over->text().isEmpty());
    /* the boxes keep their height: when this message comes, and in a small window */
    form.show();
    auto whole = [&](int line) {
      for (int i = 0; i < 5; i++)
        app.processEvents();
      int boxes = 0;
      for (QLineEdit *e : form.findChildren<QLineEdit *>())
        if (e->isVisible()) {
          boxes++;
          if (e->height() < e->sizeHint().height() || e->width() < 200) {
            printf("line %d: %s is %d x %d\n", line, qPrintable(e->accessibleName()), e->width(), e->height());
            failures++;
          }
        }
      CHECK(boxes >= 2);
    };
    whole(__LINE__);
    form.resize(form.width(), form.minimumSizeHint().height());
    whole(__LINE__);
    for (QLineEdit *e : form.findChildren<QLineEdit *>())
      if (e->accessibleName() == "MAP")
        e->setText("bathymetry_edited");
    CHECK(over->isVisible());
    whole(__LINE__);
    CHECK(over->height() >= over->heightForWidth(over->width()) && over->visibleRegion().boundingRect().height() == over->height());
    /* any template from the list */
    hub::TemplateDialog all;
    all.show();
    for (QListWidget *l : all.findChildren<QListWidget *>())
      for (int i = 0; i < l->count(); i++) {
        l->setCurrentRow(i);
        app.processEvents();
        for (QLineEdit *e : all.findChildren<QLineEdit *>())
          CHECK(!e->isVisible() || e->height() >= e->sizeHint().height());
      }
    /* who made it */
    QTimer about;
    bool seen = false;
    QObject::connect(&about, &QTimer::timeout, [&seen] {
      if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
        const QString t = box->informativeText();
        seen = t.contains("Christian dos Santos Ferreira") && t.contains("David W. Caress") && t.contains("Dale N. Chayes");
        box->close();
      }
    });
    about.start(20);
    for (QAction *a : w.findChildren<QAction *>())
      if (a->menuRole() == QAction::AboutRole)
        a->trigger();
    CHECK(seen);
  }

  printf("%d failures\n", failures);
  return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
