/*--------------------------------------------------------------------
 *    The MB-system:  mbhub.cc  26/12/2026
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
/*
 * MBHUB is the MB-System Central Hub: it shows a
 * bash script of MB-System commands as a workflow of nodes and saves it as a bash
 * script again. Options can be changed, and the script can be run as a whole or from
 * any of its steps.
 *
 * Author:  C. dos Santos Ferreira
 * Date:    December 26, 2026
 */
#include <getopt.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include <QApplication>
#include <QLoggingCategory>
#include <QFile>
#include <QFileInfo>

#include "hub_canvas.h"
#include "hub_output.h"
#include "hub_runner.h"
#include "hub_template.h"
#include "hub_widget.h"
#include "hub_window.h"
#include "mb_icons_qt.h"

constexpr char usage_message[] =
    "mbhub [--input=script | folder | --template=name [--set=NAME=value ...]]\n"
    "\t[--list-templates    print the templates and what they ask for]\n"
    "\t[--copy-template=name copy a template to your own folder, to change it there]\n"
    "\t[--dump              print the nodes, files and wires]\n"
    "\t[--output=script     save the script, unchanged, with the node positions]\n"
    "\t[--rebuild=script    save it with every command written new from its node]\n"
    "\t[--export=image.png  save a picture of the workflow]\n"
    "\t[--run [--folder=dir] run the script there, by default in the folder of the script]\n"
    "\t[--zone=name         with --run: only the steps of this zone]\n"
    "\t[--help]";

int main(int argc, char **argv) {
  static struct option options[] = {{"input", required_argument, nullptr, 'I'},   {"output", required_argument, nullptr, 'O'},
                                    {"rebuild", required_argument, nullptr, 'r'}, {"export", required_argument, nullptr, 'e'},
                                    {"run", no_argument, nullptr, 'R'},           {"folder", required_argument, nullptr, 'D'},
                                    {"dump", no_argument, nullptr, 'd'},          {"help", no_argument, nullptr, 'H'},
                                    {"template", required_argument, nullptr, 't'}, {"set", required_argument, nullptr, 's'},
                                    {"list-templates", no_argument, nullptr, 'l'}, {"copy-template", required_argument, nullptr, 'c'},
                                    {"zone", required_argument, nullptr, 'z'},
                                    {nullptr, 0, nullptr, 0}};
  QString input, output, rebuild, image, folder, from_template, zone;
  QHash<QString, QString> values;
  bool dump = false, run = false;
  int c;
  while ((c = getopt_long(argc, argv, "I:O:Hh", options, nullptr)) != -1)
    switch (c) {
    case 'I': input = QString::fromLocal8Bit(optarg); break;
    case 'O': output = QString::fromLocal8Bit(optarg); break;
    case 'r': rebuild = QString::fromLocal8Bit(optarg); break;
    case 'e': image = QString::fromLocal8Bit(optarg); break;
    case 'd': dump = true; break;
    case 'R': run = true; break;
    case 'D': folder = QString::fromLocal8Bit(optarg); break;
    case 'z': zone = QString::fromLocal8Bit(optarg).simplified(); break;
    case 't': from_template = QString::fromLocal8Bit(optarg); break;
    case 's': {
      const QString v = QString::fromLocal8Bit(optarg);
      values[v.section('=', 0, 0)] = v.section('=', 1);
      break;
    }
    case 'l':
      for (const hub::Template &t : hub::loadTemplates()) {
        printf("%s%s\n    %s. %s\n", qPrintable(t.name), t.path.isEmpty() ? "" : "  (own)", qPrintable(t.title), qPrintable(t.about));
        if (!t.problem().isEmpty())
          printf("    MISTAKE: %s\n", qPrintable(t.problem()));
        for (const hub::TemplateField &f : t.fields)
          printf("    %s=%s  %s\n", qPrintable(f.key), qPrintable(f.value), qPrintable(f.question));
      }
      printf("\nOwn templates: %s\n", qPrintable(hub::ownTemplateFolder()));
      return EXIT_SUCCESS;
    case 'c': { // prints the file, for an editor on the command line
      const QString name = QString::fromLocal8Bit(optarg), path = hub::ownTemplateFolder() + '/' + name + ".sh";
      QString error = "there is no template " + name;
      for (const hub::Template &t : hub::loadTemplates())
        if (t.name == name) {
          error.clear();
          if (t.path.isEmpty())
            hub::saveTemplate(name, t.source, false, &error);
          else
            fprintf(stderr, "mbhub: your copy is there already, nothing was changed\n");
        }
      if (!error.isEmpty()) {
        fprintf(stderr, "mbhub: %s\n", qPrintable(error));
        return EXIT_FAILURE;
      }
      printf("%s\n", qPrintable(path));
      return EXIT_SUCCESS;
    }
    case 'H':
    case 'h': printf("usage: %s\n", usage_message); return EXIT_SUCCESS;
    default: fprintf(stderr, "usage: %s\n", usage_message); return EXIT_FAILURE;
    }
  if (input.isEmpty() && optind < argc)
    input = QString::fromLocal8Bit(argv[optind]);

  QString script;
  if (!from_template.isEmpty()) {
    QString error = "there is no template " + from_template;
    for (const hub::Template &t : hub::loadTemplates())
      if (t.name == from_template) {
        error.clear();
        for (const QString &key : values.keys())
          if (std::none_of(t.fields.begin(), t.fields.end(), [&key](const hub::TemplateField &f) { return f.key == key; }))
            error = "the template does not ask for " + key;
        if (error.isEmpty())
          script = t.fill(values, &error);
      }
    if (!input.isEmpty())
      error = "--input and --template cannot be used together";
    if (!error.isEmpty()) {
      fprintf(stderr, "mbhub: %s\n", qPrintable(error));
      return EXIT_FAILURE;
    }
  }

  const bool batch = dump || run || !output.isEmpty() || !rebuild.isEmpty() || !image.isEmpty();
  if (batch && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
    qputenv("QT_QPA_PLATFORM", "offscreen");
  QApplication app(argc, argv);
  mbicons::set_application_icon("mbhub");
  QLoggingCategory::setFilterRules("qt.imageformats.tiff.warning=false"); // GeoTIFFs have tags that Qt does not know
  hub::completePath(QCoreApplication::applicationDirPath());
  if (!batch) {
    hub::HubWindow window;
    window.show();
    if (!script.isEmpty())
      window.hub()->newScript(script);
    else if (QFileInfo(input).isDir())
      window.showStart(input);
    else if (!input.isEmpty())
      window.open(input);
    return app.exec();
  }

  hub::HubWidget hub;
  hub.resize(1400, 860);
  QString error;
  if (!script.isEmpty())
    hub.newScript(script);
  if ((script.isEmpty() && !hub.openScript(input, &error)) || (!output.isEmpty() && !hub.saveScript(output, &error))) {
    fprintf(stderr, "mbhub: %s\n", qPrintable(error));
    return EXIT_FAILURE;
  }
  if (const QString other = hub::otherShell(hub.workflow().text()); !other.isEmpty() && !run)
    fprintf(stderr, "mbhub: this script is written for %s, but the Hub runs scripts with bash\n", qPrintable(other));
  if (dump)
    fputs(hub.workflow().dump().toUtf8().constData(), stdout);
  if (!rebuild.isEmpty()) {
    QFile f(rebuild);
    const QByteArray text = hub.workflow().rebuiltText().toUtf8();
    if (!f.open(QIODevice::WriteOnly) || f.write(text) != text.size() || !f.flush()) {
      fprintf(stderr, "mbhub: %s: %s\n", qPrintable(rebuild), qPrintable(f.errorString()));
      return EXIT_FAILURE;
    }
  }
  int first = 0, last = int(hub.workflow().nodes().size()) - 1;
  if (!zone.isEmpty()) {
    const QVector<hub::Zone> &zones = hub.workflow().zones();
    const auto z = std::find_if(zones.begin(), zones.end(), [&zone](const hub::Zone &x) { return x.name == zone && !x.isEmpty(); });
    if (!run || z == zones.end()) {
      fprintf(stderr, "mbhub: %s\n", !run ? "--zone is used with --run" : qPrintable("there is no zone " + zone + " with steps in the script"));
      return EXIT_FAILURE;
    }
    first = z->first;
    last = z->last;
  }
  bool good = true;
  if (run) {
    if (!folder.isEmpty())
      hub.setFolder(QFileInfo(folder).absoluteFilePath());
    good = false;
    QObject::connect(hub.runner(), &hub::Runner::finished, &app, [&](bool success, bool) {
      good = success;
      app.quit();
    });
    hub.runner()->useStandardInput();
    bool line_ended = true;
    QObject::connect(hub.output(), &hub::OutputPanel::added, &app, [&line_ended](const QString &text) {
      if (text.isEmpty())
        return;
      fputs(text.toUtf8().constData(), stdout);
      fflush(stdout); // a question has to be seen
      line_ended = text.endsWith('\n');
    });
    const bool started = hub.run(first, last);
    if (started)
      app.exec();
    if (!line_ended)
      printf("\n");
    for (int i = 0; started && i < hub.workflow().nodes().size(); i++) {
      static const char *states[] = {"not run", "waiting", "running", "done", "CHECK", "FAILED", "stopped", "out of date"};
      const hub::NodeResult &r = hub.result(i);
      printf("step %d %s: %s, %.1f s %s\n", i + 1, qPrintable(hub.workflow().nodes()[i].command), states[int(r.state)],
             double(r.milliseconds) / 1000, qPrintable(r.message));
    }
  }
  if (!image.isEmpty() && !hub.canvas()->image().save(image)) {
    fprintf(stderr, "mbhub: %s: cannot write the image\n", qPrintable(image));
    return EXIT_FAILURE;
  }
  return good ? EXIT_SUCCESS : EXIT_FAILURE;
}
