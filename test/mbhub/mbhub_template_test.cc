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

#include "hub_template_dialog.h"
#include "hub_widget.h"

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

  printf("%d failures\n", failures);
  return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
