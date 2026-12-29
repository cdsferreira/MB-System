/*--------------------------------------------------------------------
 *    The MB-system:  hub_results.cc  26/12/2026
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

#include "hub_results.h"

#include <cmath>

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImageReader>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QSlider>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QThread>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

#include "hub_canvas.h"
#include "hub_map.h"
#include "hub_selection.h"

namespace hub {

namespace {

constexpr int kMostResults = 500, kMostEarlier = 100;
constexpr int kLimit = 60000;      // ms for one program
constexpr int kPixels = 640;       // longer side of a thumbnail that is kept
constexpr double kMostCells = 4e6; // a larger grid is thinned out first
constexpr double kTooManyCells = 1e9;
enum { kNode = Qt::UserRole, kKey, kPaths, kStale, kFollows, kMade };

const QStringList &plotKinds() { // the first one that is there is opened: not every system shows PostScript
  static const QStringList kinds = {"png", "jpg", "jpeg", "pdf", "ps", "eps"};
  return kinds;
}
bool isPicture(const QString &suffix) { return plotKinds().contains(suffix) || suffix == "tif" || suffix == "tiff"; }
/* names, dates and sizes: another key when a file was written again */
QString keyOf(const QStringList &paths) {
  QString key = paths.join('\n');
  for (const QString &p : paths)
    key += QString("\n%1 %2").arg(QFileInfo(p).lastModified().toMSecsSinceEpoch()).arg(QFileInfo(p).size());
  return key;
}
bool isGrid(const QString &suffix) { return suffix == "grd" || suffix == "nc"; }

/* false: failed, took too long, or nobody waits any more */
bool runProgram(const QString &name, const QStringList &arguments, const QString &folder, const std::atomic<bool> &cancel, QString *said) {
  const QString path = QStandardPaths::findExecutable(name);
  if (path.isEmpty()) {
    *said = name + " was not found";
    return false;
  }
  QProcess p;
  p.setWorkingDirectory(folder); // no gmt.conf or gmt.history of the data folder
  p.setProcessChannelMode(QProcess::MergedChannels);
  p.start(path, arguments);
  QElapsedTimer t;
  t.start();
  while (!p.waitForFinished(50) && p.state() != QProcess::NotRunning)
    if (cancel || t.elapsed() > kLimit) {
      p.kill();
      p.waitForFinished(1000);
      *said = "it took too long";
      return false;
    }
  *said = QString::fromUtf8(p.readAll()).trimmed();
  return p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
}

Thumbnail failed(const QString &why) {
  Thumbnail t;
  t.about = "No thumbnail: " + why.left(300);
  return t;
}

Thumbnail ofGrid(const QString &path, const QString &temporary, const QString &mine, const std::atomic<bool> &cancel) {
  QString t;
  if (!runProgram("gmt", {"grdinfo", path, "--GMT_HISTORY=false"}, temporary, cancel, &t))
    return failed(t);
  auto number = [&t](const char *name) {
    const QRegularExpressionMatch m = QRegularExpression(QString("\\b%1: (\\S+)").arg(name)).match(t);
    return m.hasMatch() ? m.captured(1).toDouble() : std::nan("");
  };
  const double nx = number("n_columns"), ny = number("n_rows"), low = number("v_min"), high = number("v_max");
  const double width = number("x_max") - number("x_min"), height = number("y_max") - number("y_min");
  if (!(nx > 0) || !(ny > 0) || !(width > 0) || !(height > 0))
    return failed("not a grid that GMT can read");
  const bool geographic = t.contains("[Geographic grid]");
  const double middle = geographic ? std::cos((number("y_min") + number("y_max")) / 2 * M_PI / 180) : 1;
  const QString what = QRegularExpression("v_max: \\S+ name: (.*)").match(t).captured(1).trimmed();
  const QString cell = geographic ? QString("about %1 x %2 m").arg(width / nx * 111320 * middle, 0, 'f', 1).arg(height / ny * 110570, 0, 'f', 1)
                                  : QString("%1 x %2").arg(width / nx, 0, 'g', 4).arg(height / ny, 0, 'g', 4);
  Thumbnail made;
  made.aspect = width * middle / height;
  made.about = QString("%1: %2 to %3\n%4 x %5 cells of %6").arg(what.isEmpty() ? "Values" : what).arg(low, 0, 'g', 7).arg(high, 0, 'g', 7).arg(nx, 0, 'f', 0).arg(ny, 0, 'f', 0).arg(cell);
  if (!(low < high) || nx * ny > kTooManyCells) {
    made.about += nx * ny > kTooManyCells ? "\nNo thumbnail: too large" : std::isnan(low) ? "\nNo thumbnail: the grid is empty" : "\nNo thumbnail: all values are the same";
    return made;
  }
  if (what == "Amplitude" || what == "Sidescan") {
    QString why;
    if (!greyPictures(path, kPixels, temporary, cancel, &made.image, &made.equalized, &why)) {
      made.image = made.equalized = {};
      made.about += "\nNo thumbnail: " + why;
    }
    return made;
  }
  QString grid = path;
  const QString small = mine + ".grd", picture = mine + ".ppm";
  if (nx * ny > kMostCells) {
    const double thin = std::sqrt(nx * ny / kMostCells * 4);
    if (!runProgram("gmt", {"grdsample", path, "-nn", QString("-I%1+n/%2+n").arg(qMax(2, int(nx / thin))).arg(qMax(2, int(ny / thin))), "-G" + small, "--GMT_HISTORY=false"}, temporary, cancel, &t)) {
      QFile::remove(small);
      return failed(t);
    }
    grid = small;
  }
  runProgram("gmt", {"grdimage", grid, "-Chaxby", "-JX10c", "-I+d", "-A" + picture, "--GMT_HISTORY=false"}, temporary, cancel, &t);
  made.image = QImage(picture);
  QFile::remove(small);
  QFile::remove(picture);
  if (made.image.isNull())
    made.about += "\nNo thumbnail: " + t.left(300);
  return made;
}

/* without the empty margin of the page */
QImage trimmed(const QImage &page) {
  const QImage image = page.convertToFormat(QImage::Format_RGB32);
  QRect used;
  const QRgb white = qRgb(255, 255, 255);
  for (int y = 0; y < image.height(); y++) {
    const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
    int from = 0, to = image.width() - 1;
    while (from < image.width() && line[from] == white)
      from++;
    while (to > from && line[to] == white)
      to--;
    if (from < image.width())
      used |= QRect(QPoint(from, y), QPoint(to, y));
  }
  return used.isEmpty() ? image : image.copy(used.adjusted(-6, -6, 6, 6) & image.rect());
}

} // namespace

Thumbnail makeThumbnail(const QStringList &paths, const QString &temporary, const std::atomic<bool> &cancel) {
  const QString mine = temporary + '/' + QUuid::createUuid().toString(QUuid::Id128);
  if (isGrid(QFileInfo(paths.first()).suffix().toLower())) {
    Thumbnail t = ofGrid(paths.first(), temporary, mine, cancel);
    if (qMax(t.image.width(), t.image.height()) > kPixels)
      t.image = t.image.scaled(kPixels, kPixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return t;
  }
  QString why = "not a picture that can be read";
  /* a ready picture is faster than Ghostscript, but only if it is not older than the plot */
  QStringList order;
  QDateTime newest;
  for (const QString &p : paths) {
    const QString suffix = QFileInfo(p).suffix().toLower();
    if (suffix == "ps" || suffix == "eps" || suffix == "pdf") {
      order.append(p);
      if (suffix != "pdf")
        newest = QFileInfo(p).lastModified();
    }
    else
      order.prepend(p);
  }
  for (const QString &p : order) {
    if (cancel)
      break;
    const QString suffix = QFileInfo(p).suffix().toLower();
    Thumbnail t;
    if (suffix == "ps" || suffix == "eps" || suffix == "pdf") {
      const QString picture = mine + ".ppm";
      runProgram("gs", {"-q", "-dSAFER", "-dBATCH", "-dNOPAUSE", "-dFirstPage=1", "-dLastPage=1", "-dTextAlphaBits=4", "-dGraphicsAlphaBits=2", "-dAutoRotatePages=/None", "-sDEVICE=ppmraw", "-r60",
                        "-sOutputFile=" + picture, p}, temporary, cancel, &why);
      t.image = QImage(picture);
      QFile::remove(picture);
    }
    else {
      if (newest.isValid() && QFileInfo(p).lastModified() < newest && order.size() > 1)
        continue;
      QImageReader reader(p);
      reader.setAutoTransform(true);
      const QSize size = reader.size();
      if (qMax(size.width(), size.height()) > kPixels * 2)
        reader.setScaledSize(size.scaled(kPixels * 2, kPixels * 2, Qt::KeepAspectRatio));
      t.image = reader.read();
      if (t.image.isNull())
        why = reader.errorString();
      else if (size.isValid())
        t.about = QString("%1 x %2 pixels").arg(size.width()).arg(size.height());
    }
    if (t.image.isNull())
      continue;
    t.image = trimmed(t.image);
    if (qMax(t.image.width(), t.image.height()) > kPixels)
      t.image = t.image.scaled(kPixels, kPixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    t.aspect = qreal(t.image.width()) / t.image.height();
    return t;
  }
  return failed(why);
}

/* true if one of the files in a grid was processed after the grid was made; mbgrid lists them beside it */
static bool filesNewer(const QString &grid) {
  const QFileInfo info(grid);
  QFile list(info.path() + '/' + info.completeBaseName() + ".mb-1");
  if (!list.open(QIODevice::ReadOnly))
    return false;
  while (!list.atEnd()) {
    QString line = QString::fromUtf8(list.readLine()).trimmed();
    const bool processed = line.startsWith("P:");
    if (processed || line.startsWith("R:"))
      line.remove(0, 2);
    static const QRegularExpression numbers("\\s+-?\\d+(\\s+[\\d.eE+-]+)?$"); // format and weight
    QFileInfo file(QDir(info.path()).filePath(line.remove(numbers)));
    if (processed)
      if (const QFileInfo p(file.path() + '/' + file.completeBaseName() + "p." + file.suffix()); p.isFile())
        file = p;
    if (file.isFile() && file.lastModified() > info.lastModified())
      return true;
  }
  return false;
}

QVector<ResultFile> resultsOf(const Workflow &workflow, const QString &folder, const QVector<EarlierResult> &earlier) {
  const QDir dir(folder);
  struct Found {
    int node;
    bool sure; // written by this step, not only named in it
  };
  QStringList order; // the name without the suffix for plots, the whole name for grids and GeoTIFFs
  QHash<QString, Found> found;
  auto add = [&](const QString &file, int node, bool sure) {
    if (file.isEmpty() || file.startsWith('-') || file.contains(QRegularExpression("[$`{*?\\[\\n]")))
      return;
    const QFileInfo info(QDir::cleanPath(dir.filePath(file.startsWith("~/") ? QDir::homePath() + file.mid(1) : file)));
    const QString suffix = info.suffix().toLower();
    if (!isPicture(suffix) && !isGrid(suffix))
      return;
    const QString key = plotKinds().contains(suffix) ? info.path() + '/' + info.completeBaseName() : info.filePath();
    auto it = found.find(key);
    if (it == found.end()) {
      order << key;
      found.insert(key, {node, sure});
    }
    else if (sure) // the last one that writes it
      *it = {node, sure};
  };
  for (int i = 0; i < workflow.nodes().size() && order.size() < kMostResults; i++) {
    const Node &n = workflow.nodes()[i];
    if (n.off)
      continue;
    bool sure;
    const QStringList names = resultNames(workflow, i, &sure);
    for (const QString &name : names)
      add(name, i, sure || std::any_of(n.outputs.begin(), n.outputs.end(), [&name](const Pin &p) { return p.main && p.file == name; }));
  }
  const qsizetype own = order.size();
  QHash<QString, const EarlierResult *> made;
  for (const EarlierResult &e : earlier) {
    if (order.size() >= own + kMostEarlier)
      break;
    const qsizetype before = order.size();
    add(e.file, -1, false);
    if (order.size() > before)
      made[order.last()] = &e;
  }
  QVector<ResultFile> results;
  QSet<QString> shown; // a run on a part of the files is remembered with its own names
  for (const QString &key : order) {
    ResultFile r;
    r.node = found[key].node;
    if (const EarlierResult *e = made.value(key)) {
      r.made = e->made;
      r.difference = e->difference;
    }
    if (QFileInfo(key).isFile() && (isGrid(QFileInfo(key).suffix().toLower()) || isPicture(QFileInfo(key).suffix().toLower())))
      r.paths << key;
    else
      for (const QString &kind : plotKinds())
        if (QFileInfo(key + '.' + kind).isFile())
          r.paths << key + '.' + kind;
    if (r.node < 0 && (r.paths.isEmpty() || shown.contains(r.paths.first())))
      continue;
    const qsizetype first = results.size();
    if (!r.paths.isEmpty())
      results << r;
    /* and those of runs on a part of the files */
    QHash<QString, qsizetype> others;
    for (const QString &kind : r.paths.size() == 1 && r.paths.first() == key ? QStringList() : plotKinds())
      for (const QString &path : selectionResults(key + '.' + kind)) {
        const QString stem = path.chopped(kind.size() + 1);
        if (others.contains(stem))
          results[others[stem]].paths << path;
        else {
          others[stem] = results.size();
          results << ResultFile{{path}, r.node, true};
        }
      }
    if (r.paths.isEmpty() || r.paths.first() == key)
      for (const QString &path : isGrid(QFileInfo(key).suffix().toLower()) || isPicture(QFileInfo(key).suffix().toLower()) ? selectionResults(key) : QStringList())
        results << ResultFile{{path}, r.node, true};
    for (qsizetype i = first; i < results.size(); i++) {
      results[i].made = r.made;
      for (const QString &path : std::as_const(results[i].paths))
        shown << path;
    }
  }
  /* the states of the steps are those for all files: here the times of the files tell */
  auto time = [](const ResultFile &r) { return QFileInfo(r.paths.first()).lastModified(); };
  for (ResultFile &r : results)
    r.old = r.selection && isGrid(QFileInfo(r.paths.first()).suffix().toLower()) && filesNewer(r.paths.first());
  for (const ResultFile &grid : std::as_const(results)) {
    if (!grid.selection || grid.node < 0 || !isGrid(QFileInfo(grid.paths.first()).suffix().toLower()))
      continue;
    const QVector<int> after = workflow.dependents(grid.node);
    for (ResultFile &r : results)
      if (r.selection && after.contains(r.node) && (grid.old || time(r) < time(grid)))
        r.old = true;
  }
  return results;
}

/*--------------------------------------------------------------------*/

ResultsPanel::ResultsPanel(QWidget *parent) : QWidget(parent) {
  list_ = new QListWidget;
  list_->setViewMode(QListView::IconMode);
  list_->setMovement(QListView::Static);
  list_->setResizeMode(QListView::Adjust);
  list_->setUniformItemSizes(true);
  list_->setWordWrap(false);
  list_->setTextElideMode(Qt::ElideMiddle);
  list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
  list_->setSpacing(4);
  list_->setFrameShape(QFrame::NoFrame);
  list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  list_->setContextMenuPolicy(Qt::CustomContextMenu);
  list_->setAccessibleName("Results");
  empty_ = new QLabel("The grids and plots of the script appear here.");
  empty_->setAlignment(Qt::AlignCenter);
  empty_->setForegroundRole(QPalette::PlaceholderText);
  stack_ = new QStackedWidget;
  stack_->addWidget(empty_);
  stack_->addWidget(list_);
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(stack_);
  size_ = new QSlider(Qt::Horizontal);
  size_->setRange(80, 400);
  size_->setValue(150);
  size_->setFixedWidth(120);
  size_->setToolTip("Size of the thumbnails");
  size_->setAccessibleName("Size of the thumbnails");
  pool_.setMaxThreadCount(qBound(1, QThread::idealThreadCount() / 2, 4));
  connect(size_, &QSlider::valueChanged, this, &ResultsPanel::resizeItems);
  /* clicked also comes for the first half of a double-click, which does no harm */
  connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem *i) { emit nodeWanted(i->data(kNode).toInt()); });
  connect(list_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *i) { open(i->data(kPaths).toStringList().first()); });
  connect(list_, &QListWidget::customContextMenuRequested, this, &ResultsPanel::showMenu);
  resizeItems();
}

ResultsPanel::~ResultsPanel() {
  cancel_ = true;
  pool_.clear();
  pool_.waitForDone();
}

void ResultsPanel::resizeItems() {
  const int s = size_->value();
  list_->setIconSize(QSize(s, s));
  list_->setGridSize(QSize(s + 16, s + 2 * list_->fontMetrics().height() + 16));
  for (int i = 0; i < list_->count(); i++)
    draw(list_->item(i));
}

void ResultsPanel::setEqualized(bool on) {
  equalized_ = on;
  resizeItems();
}

void ResultsPanel::draw(QListWidgetItem *item) {
  const Known &k = known_[item->data(kKey).toString()];
  const qreal scale = devicePixelRatioF();
  const int s = size_->value();
  QPixmap p(QSize(s, s) * scale);
  p.setDevicePixelRatio(scale);
  p.fill(Qt::transparent);
  QPainter painter(&p);
  painter.setRenderHint(QPainter::SmoothPixmapTransform);
  QRectF place(0, 0, s, s);
  if (!k.thumbnail.image.isNull()) {
    const qreal a = qBound(0.05, k.thumbnail.aspect, 20.0);
    const QSizeF size = a > 1 ? QSizeF(s, s / a) : QSizeF(s * a, s);
    place = QRectF(QPointF((s - size.width()) / 2, (s - size.height()) / 2), size);
    const QImage &image = equalized_ && !k.thumbnail.equalized.isNull() ? k.thumbnail.equalized : k.thumbnail.image;
    painter.fillRect(place, k.thumbnail.equalized.isNull() ? QColor(Qt::white) : QColor(222, 226, 230)); // empty cells are not the highest value
    if (item->data(kStale).toBool())
      painter.setOpacity(0.45);
    painter.drawImage(place, image.scaled((size * scale).toSize().expandedTo(QSize(1, 1)), Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    painter.setOpacity(1);
  }
  else {
    painter.setPen(palette().color(QPalette::PlaceholderText));
    painter.drawText(place, Qt::AlignCenter, k.ready ? "no thumbnail" : "...");
  }
  painter.setPen(palette().color(QPalette::Mid));
  painter.drawRect(place.adjusted(0.5, 0.5, -0.5, -0.5));
  if (item->data(kStale).toBool())
    drawClock(&painter, place.topLeft() + QPointF(14, 14), 11, !item->data(kFollows).toBool());
  painter.end();
  QIcon icon;
  icon.addPixmap(p, QIcon::Normal);
  icon.addPixmap(p, QIcon::Selected); // not tinted
  item->setIcon(icon);
  QStringList names;
  for (const QString &path : item->data(kPaths).toStringList())
    names << QString("%1, %2, %3").arg(QFileInfo(path).fileName(), QLocale().formattedDataSize(QFileInfo(path).size()), QFileInfo(path).lastModified().toString("yyyy-MM-dd HH:mm:ss"));
  if (item->data(kNode).toInt() < 0) {
    item->setToolTip(QString("%1\n%2Not made by a step of this script, but by: %3\nDouble-click: opens it.").arg(names.join('\n'), k.thumbnail.about.isEmpty() ? QString() : k.thumbnail.about + '\n', item->data(kMade).toString()));
    return;
  }
  item->setToolTip(QString("%1\n%2%3\nClick: shows step %4, which made it. Double-click: opens it.")
                       .arg(names.join('\n'), k.thumbnail.about.isEmpty() ? QString() : k.thumbnail.about + '\n', item->data(kStale).toBool() ? "Out of date: the step has to run again.\n" : "")
                       .arg(item->data(kNode).toInt() + 1).trimmed());
}

void ResultsPanel::refresh(const Workflow &workflow, const QVector<NodeResult> &results, const QString &folder, const QVector<EarlierResult> &earlier) {
  const QVector<ResultFile> files = resultsOf(workflow, folder, earlier);
  folder_ = folder;
  const QSignalBlocker quiet(list_);
  bool changed = list_->count() != files.size();
  QSet<QString> used;
  QStringList before;
  for (const QListWidgetItem *i : list_->selectedItems())
    before << i->data(kPaths).toStringList().first();
  while (list_->count() > files.size())
    delete list_->takeItem(list_->count() - 1);
  for (int i = 0; i < files.size(); i++) {
    const ResultFile &f = files[i];
    const QString key = keyOf(f.paths);
    used << key;
    QListWidgetItem *item = list_->item(i);
    if (!item)
      item = new QListWidgetItem(list_);
    const bool own = f.node >= 0 && f.node < results.size();
    const NodeState state = own ? results[f.node].state : NodeState::None;
    const bool follows = !f.selection && own && results[f.node].follows;
    const bool stale = f.selection ? f.old : state == NodeState::Outdated || state == NodeState::Failed;
    const QString shown = plotKinds().contains(QFileInfo(f.paths.first()).suffix().toLower()) ? QFileInfo(f.paths.first()).completeBaseName() : QFileInfo(f.paths.first()).fileName();
    const QString label = shown + (stale ? "\nout of date" : f.node < 0 ? '\n' + f.note() + (f.selection ? ", some files" : "") : QString(f.selection ? "\nstep %1, some files" : "\nstep %1").arg(f.node + 1));
    if (item->data(kKey).toString() == key && item->data(kNode).toInt() == f.node && item->data(kStale).toBool() == stale && item->data(kFollows).toBool() == follows && item->text() == label && item->data(kMade).toString() == f.made)
      continue;
    changed = true;
    item->setText(label);
    item->setData(kNode, f.node);
    item->setData(kKey, key);
    item->setData(kPaths, f.paths);
    item->setData(kStale, stale);
    item->setData(kFollows, follows);
    item->setData(kMade, f.made);
    item->setSelected(before.contains(f.paths.first()));
    if (!known_.contains(key)) {
      known_[key] = {};
      waiting_++;
      const QStringList paths = f.paths;
      const QString temporary = temporary_.path();
      pool_.start([this, key, paths, temporary] {
        Thumbnail t;
        if (!cancel_)
          t = makeThumbnail(paths, temporary, cancel_);
        if (cancel_)
          return;
        QMetaObject::invokeMethod(this, [this, key, paths, t] {
          waiting_--;
          if (!known_.contains(key))
            return;
          known_[key] = {t, true};
          for (int k = 0; k < list_->count(); k++)
            if (list_->item(k)->data(kKey).toString() == key)
              draw(list_->item(k));
          redraw();
          if (keyOf(paths) != key)
            emit filesChanged(); // written again meanwhile
        }, Qt::QueuedConnection);
      });
    }
    draw(item);
  }
  for (auto it = known_.begin(); it != known_.end();)
    it = used.contains(it.key()) ? std::next(it) : known_.erase(it);
  stack_->setCurrentWidget(files.isEmpty() ? static_cast<QWidget *>(empty_) : list_);
  if (changed)
    redraw();
}

/* All of the list, as after a change of the size: new pictures were seen to stay away until then. */
void ResultsPanel::redraw() {
  list_->doItemsLayout();
  list_->viewport()->update();
}

void ResultsPanel::selectNode(int node) {
  const QSignalBlocker quiet(list_);
  QListWidgetItem *first = nullptr;
  bool same = false; // the person has just clicked one of them
  for (int i = 0; i < list_->count(); i++)
    same = same || (list_->item(i)->isSelected() && list_->item(i)->data(kNode).toInt() == node);
  if (same)
    return;
  for (int i = 0; i < list_->count(); i++) {
    const bool its = node >= 0 && list_->item(i)->data(kNode).toInt() == node;
    list_->item(i)->setSelected(its);
    if (its && !first)
      first = list_->item(i);
  }
  if (first)
    list_->scrollToItem(first);
}

void ResultsPanel::open(const QString &path) {
  if (!QFileInfo::exists(path))
    return;
  /* grids have no program of their own on most systems */
  if (isGrid(QFileInfo(path).suffix().toLower()) && !QStandardPaths::findExecutable("mbgrdviz-qt").isEmpty())
    QProcess::startDetached("mbgrdviz-qt", {"-I", path}, folder_);
  else
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void ResultsPanel::showMenu(const QPoint &at) {
  const QListWidgetItem *item = list_->itemAt(at);
  if (!item)
    return;
  const QStringList paths = item->data(kPaths).toStringList();
  QMenu menu;
  for (const QString &p : paths)
    menu.addAction("Open " + QFileInfo(p).fileName(), this, [this, p] { open(p); });
  menu.addSeparator();
  if (paths.first().endsWith(".grd") || paths.first().endsWith(".nc"))
    menu.addAction("Show on Survey Map", this, [this, p = paths.first()] { emit mapWanted(p); });
  menu.addAction("Open Folder", this, [p = paths.first()] { QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(p).path())); });
  menu.exec(list_->viewport()->mapToGlobal(at));
}

} // namespace hub
