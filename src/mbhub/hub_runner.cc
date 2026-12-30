/*--------------------------------------------------------------------
 *    The MB-system:  hub_runner.cc  26/12/2026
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

#include "hub_runner.h"

#include <algorithm>
#include <cstring>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QTimer>
#include <QUuid>

#ifdef Q_OS_UNIX
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace hub {

namespace {

/* shell text that later nodes may need also when the run starts after it */
bool changesShell(const QString &text) {
  static const QRegularExpression re("^(cd|export|source|\\.|set|shopt|alias|declare|typeset|umask|pushd|popd|unset|function)\\s"
                                     "|^[A-Za-z_]\\w*\\s*\\(\\)"
                                     "|^[A-Za-z_]\\w*=");
  return re.match(text).hasMatch();
}

const QSet<QString> &bashCommands() {
  static const QSet<QString> names = {"echo", "printf", "test", "[", "true", "false", ":", "let", "type", "command",
                                      "kill", "pwd",    "hash", "times", "ulimit", "builtin", "enable", "help", "jobs", "logout"};
  return names;
}

/* Commands that only tidy up: "rm *.lck" ends with an error if there is no such file, and scripts
 * do not care. The run goes on, as in bash. */
bool tidiesUp(const Node &n) {
  static const QSet<QString> names = {"rm", "rmdir", "mkdir", "chmod", "touch", "ls", "echo", "open"};
  return n.kind == NodeKind::Plain && names.contains(n.command);
}

} // namespace

Runner::Runner(QObject *parent) : QObject(parent) {}

Runner::~Runner() {
  if (process_) {
    process_->disconnect(this);
#ifdef Q_OS_UNIX
    /* a program cannot end while its last output waits in the terminal: read it, for nobody */
    delete notifier_;
    notifier_ = nullptr;
    signalAll(SIGTERM);
    char unused[65536];
    for (int i = 0; i < 75 && !process_->waitForFinished(20); i++)
      while (::read(terminal_, unused, sizeof(unused)) > 0 && i < 75)
        i++;
    signalAll(SIGKILL); // also what bash left behind
    closeTerminal();
#else
    endAll();
#endif
    process_->waitForFinished(1000);
  }
  closeTerminal();
}

#ifdef Q_OS_WIN
/* the numbers of the bash for Windows, which reports crashes of Windows programs in this way too */
enum { SIG_ILL = 4, SIG_TRAP = 5, SIG_ABRT = 6, SIG_FPE = 8, SIG_KILL = 9, SIG_BUS = 10, SIG_SEGV = 11, SIG_TERM = 15 };
#else
enum { SIG_ILL = SIGILL, SIG_TRAP = SIGTRAP, SIG_ABRT = SIGABRT, SIG_FPE = SIGFPE, SIG_KILL = SIGKILL, SIG_BUS = SIGBUS, SIG_SEGV = SIGSEGV, SIG_TERM = SIGTERM };
#endif

/* bash gives 128 and the signal; empty: not one that a crash or a kill sends */
static QString signalName(int code) {
  switch (code - 128) {
  case SIG_SEGV: return "crashed (segmentation fault)";
  case SIG_BUS: return "crashed (bus error)";
  case SIG_ABRT: return "crashed (it aborted itself)";
  case SIG_FPE: return "crashed (arithmetic error, such as a division by zero)";
  case SIG_ILL: return "crashed (illegal instruction)";
  case SIG_TRAP: return "crashed (trap)";
  case SIG_KILL: return "was killed, by a person or by the system when the memory was full";
  case SIG_TERM: return "was ended from outside";
  }
  return {};
}

QVector<int> stepRange(int first, int last) {
  QVector<int> steps;
  for (int i = first; i <= last; i++)
    steps << i;
  return steps;
}

/* bash also runs scripts, which have no ending on Windows */
static QString findCommand(const QString &name) {
  const QString program = QStandardPaths::findExecutable(name);
#ifdef Q_OS_WIN
  if (program.isEmpty())
    for (const QString &folder : qEnvironmentVariable("PATH").split(';', Qt::SkipEmptyParts))
      if (QFileInfo(folder + '/' + name).isFile())
        return folder + '/' + name;
#endif
  return program;
}

QStringList Runner::missingPrograms(const Workflow &workflow, const QVector<int> &nodes) {
  /* the script may set the path, or define the name as a function */
  QSet<QString> functions;
  static const QRegularExpression function("^(?:function\\s+)?([A-Za-z_][\\w-]*)\\s*\\(\\)");
  for (const Statement &s : workflow.script().statements) {
    if (s.off)
      continue;
    if (s.text.contains(QRegularExpression("\\bPATH=")) || s.text.startsWith("source ") || s.text.startsWith(". "))
      return {};
    functions << function.match(s.text).captured(1);
  }
  QStringList missing;
  for (int i : nodes) {
    const Node &n = workflow.nodes()[i];
    if (n.off || n.kind == NodeKind::Shell || missing.contains(n.command) || functions.contains(n.command) ||
        bashCommands().contains(n.command))
      continue;
    if (!n.command.contains('/') && findCommand(n.command).isEmpty())
      missing << n.command;
  }
  return missing;
}

/* Many MB-System programs return 0, as after success, when they gave up: a missing input file in
 * mbgrid, for one. What they print is the only sign. */
void Runner::readLines(const QString &text) {
  static const QRegularExpression gave_up("Program (<[^>]*> )?[Tt]erminated|(unrecognized|invalid|illegal|[Uu]nknown) option|"
                                          "option requires an argument|Unrecognized mbset command|Input Data Type:\\s+Unknown|"
                                          "^\\s*Bins set using data:\\s+0\\s*$");
  /* as bash reports it: x.cmd: line 3: 4711 Segmentation fault: 11  mbgrid ... */
  static const QRegularExpression crash("line \\d+:\\s+\\d+ (Segmentation fault|Bus error|Abort trap|Aborted|Illegal instruction|"
                                        "Floating point exception|Trace/BPT trap|Trace/breakpoint trap)[^A-Za-z]*(.*)$");
  /* GMT catches the signal itself */
  static const QRegularExpression caught("Caught signal number \\d+ \\(([A-Za-z ]+)");
  static const QRegularExpression trouble("Unable to open|MBIO Error returned|Error returned from GMT|Traceback \\(most recent");
  line_ += text;
  int from = 0;
  for (int at; (at = int(line_.indexOf('\n', from))) >= 0; from = at + 1) {
    const QString line = line_.mid(from, at - from);
    const QRegularExpressionMatch died = crash.match(line);
    if (died.hasMatch() && !crashed_ && !behind_) {
      /* the end of a single command is known from its status: this is one that an earlier step
       * left running, such as a viewer */
      behind_ = line.contains(QFileInfo(script_->fileName()).fileName()) && nodes_[current_].kind != NodeKind::Shell;
      crashed_ = !behind_;
      complaint_ = QString(behind_ ? "a program in the background crashed (%1)" : "a program crashed (%1)").arg(died.captured(1).toLower());
      const QString what = died.captured(2).remove("core dumped)").simplified();
      if (!what.isEmpty())
        complaint_ += ": " + what.left(100);
    }
    const QRegularExpressionMatch signal = caught.match(line);
    if (signal.hasMatch() && !crashed_) {
      crashed_ = true;
      complaint_ = QString("a program crashed (%1)").arg(signal.captured(1).trimmed().toLower());
    }
    locked_ += line.contains("Data not processed - out of date - locked:");
    const bool bad = gave_up.match(line).hasMatch();
    if (!bad && !trouble.match(line).hasMatch())
      continue;
    gave_up_ = gave_up_ || bad;
    if (complaint_.isEmpty())
      complaint_ = line.contains("Bins set using data") ? QString("the grid is empty, no data were found for it") : line.simplified().left(200);
  }
  line_ = line_.mid(from).right(2000);
}

QString Runner::runScript(const Workflow &workflow, const QVector<int> &nodes, bool stop_at_error, const QString &token, const QHash<int, QString> &other_texts) {
#ifdef Q_OS_WIN
  /* The pipe with the answers comes as the error output, the only other one that this bash takes over. It
   * waits for the first answer: until then stop() could not reach the programs that it starts. */
  QString t = "exec 8<&2 2>&1 9>&1; read -r -u 8 __mbhub_go || exit 1\n"
              /* bash shows the question of "read -p" only in a terminal; here if no answer is waiting */
              "read() {\n"
              "  if ! builtin read -t 0; then\n"
              "    local __mbhub_word __mbhub_next=\n"
              "    for __mbhub_word in \"$@\"; do\n"
              "      if [ \"$__mbhub_next\" ]; then printf %s \"$__mbhub_word\" >&2; break; fi\n"
              "      case \"$__mbhub_word\" in -p|-[ers]p|-[ers][ers]p) __mbhub_next=1;; -p*) printf %s \"${__mbhub_word#-p}\" >&2; break;; esac\n"
              "    done\n"
              "  fi\n"
              "  builtin read \"$@\"\n"
              "}\n"
              "export -f read\n";
  const QString here = "$(pwd -W)"; // C:/data and not /c/data
#else
  QString t = "exec 9>&1\n"; // for the reports, wherever the script sends its output
  const QString here = "$PWD";
#endif
  auto mark = [&token](const QString &fields) { return "'\\033]mbhub;" + token + ";" + fields + "\\007'"; };
  /* the reports leave $? as it was; with set -e the restoring itself would end the script */
  const QString restore = "case $- in *e*) ;; *) (exit $__mbhub) ;; esac\n";
  const int last = nodes.isEmpty() ? -1 : nodes.last();
  int node = 0;
  for (const Statement &s : workflow.script().statements) {
    if (s.kind == StatementKind::Assignment) {
      if (node <= last)
        t += s.text + "\n";
      continue;
    }
    const int i = node++;
    if (i > last)
      break;
    if (s.off)
      continue;
    if (!nodes.contains(i)) {
      if (s.kind == StatementKind::Shell && changesShell(s.text))
        t += s.text + "\n";
      continue;
    }
    t += "__mbhub=$?; printf " + mark("start;" + QString::number(i)) + " >&9\n";
    /* of a pipe, $? is only the end of its last program */
    const QString ended = "__mbhub=$? __mbhub_pipe=${PIPESTATUS[*]}\n";
    if (other_texts.contains(i))
      t += "builtin read -r -u 8 __mbhub_go || exit 1\nif [ \"$__mbhub_go\" = other ]; then\n" + restore + other_texts[i] + "\n" + ended +
           "else\n" + restore + s.text + "\n" + ended + "fi\n";
    else
      t += restore + s.text + "\n" + ended;
    t += "printf " + mark("end;" + QString::number(i) + ";%s;%s;%s") +
         " \"$__mbhub\" \"$__mbhub_pipe\" \"" + here + "\" >&9\n";
    /* the answer comes from endNode(), which knows more than the exit status */
    t += stop_at_error && !tidiesUp(workflow.nodes()[i])
             ? "builtin read -r -u 8 __mbhub_go || exit 1; [ \"$__mbhub_go\" = go ] || exit $((__mbhub ? __mbhub : 1))\n"
             : restore;
  }
  return t;
}

QString findBash(const QString &own_folder) {
#ifdef Q_OS_WIN
  /* the installer of MB-System puts it beside the programs, but not into the PATH */
  QStringList folders = qEnvironmentVariable("PATH").split(';', Qt::SkipEmptyParts);
  folders.prepend(own_folder);
  for (const QString &folder : folders)
    if (const QFileInfo f(QDir::cleanPath(folder + "/../msys/usr/bin/bash.exe")); !folder.isEmpty() && f.isFile())
      return f.filePath();
  /* the bash.exe of Windows itself starts a Linux system, which has not these programs */
  const QString windows = QDir::fromNativeSeparators(qEnvironmentVariable("SystemRoot", "C:/Windows")) + '/';
  for (const QString &folder : folders) {
    const QFileInfo f(QDir::cleanPath(folder + "/bash.exe"));
    if (!folder.isEmpty() && f.isFile() && !f.filePath().startsWith(windows, Qt::CaseInsensitive) && !f.filePath().contains("/WindowsApps/", Qt::CaseInsensitive))
      return f.filePath();
  }
  return {};
#else
  Q_UNUSED(own_folder)
  return QStandardPaths::findExecutable("bash");
#endif
}

void completePath(const QString &own_folder) {
  auto add = [](const QString &program, const QString &folder) {
    if (QStandardPaths::findExecutable(program).isEmpty() && !QStandardPaths::findExecutable(program, {folder}).isEmpty())
      qputenv("PATH", QFile::encodeName(folder) + QDir::listSeparator().toLatin1() + qgetenv("PATH"));
  };
  add("mbinfo", own_folder);
#ifdef Q_OS_MACOS
  for (const char *folder : {"/opt/local/bin", "/opt/homebrew/bin", "/usr/local/bin"})
    add("gmt", folder);
#endif
#ifdef Q_OS_WIN
  /* The programs that come with bash go before those of Windows with the same names (sort, find), and
   * those of MB-System before both, as in the MB-System Shell. */
  const QString bash = findBash(own_folder), mbinfo = QStandardPaths::findExecutable("mbinfo");
  QStringList path = qEnvironmentVariable("PATH").split(';', Qt::SkipEmptyParts);
  for (const QString &program : {bash, mbinfo})
    if (!program.isEmpty())
      path.prepend(QDir::toNativeSeparators(QFileInfo(program).path()));
  path.removeDuplicates();
  _wputenv_s(L"PATH", qUtf16Printable(path.join(';')));
#endif
}

/* Programs with the names of the viewers. They leave files that are plots or pictures closed and hand all else
 * to the real program. mbdefaults names the viewer to the plot scripts of the mbm_ macros. */
static std::unique_ptr<QTemporaryDir> makeStandIns() {
  auto dir = std::make_unique<QTemporaryDir>(QDir::tempPath() + "/mbhub_viewers_XXXXXX");
  auto put = [&dir](const QString &name, const QString &text) {
    QFile f(dir->filePath(name));
    if (f.open(QIODevice::WriteOnly)) {
      f.write(text.toUtf8());
      f.close();
      f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    }
  };
  auto quoted = [](QString path) { return "'" + path.replace("'", "'\\''") + "'"; };
  const QString hold = "#!/bin/sh\nn=0\nfor a in \"$@\"; do\n  case \"$a\" in\n"
                       "  *.ps|*.eps|*.pdf|*.tif|*.tiff|*.png|*.jpg|*.jpeg|*.PS|*.PDF|*.TIF|*.PNG|*.JPG) [ -f \"$a\" ] && n=1 && echo \"Not opened: $a. The tab Results of the Hub shows it.\";;\n  esac\ndone\n";
  if (!dir->isValid())
    return nullptr;
  put("mbhub_no_viewer", hold + "exit 0\n");
  for (const char *name : {"open", "gio", "xdg-open", "evince", "okular", "gv", "ggv", "ghostview", "xpsview", "pageview", "feh", "eog", "display", "cygstart"}) {
    const QString real = QStandardPaths::findExecutable(name);
    if (!real.isEmpty()) // a script asks which of them are there
      put(name, hold + "[ $n = 1 ] || exec " + quoted(real) + " \"$@\"\n");
  }
  const QString real = QStandardPaths::findExecutable("mbdefaults");
  if (!real.isEmpty()) // only what a script reads, not what a person sees
    put("mbdefaults", "#!/bin/sh\nif [ $# = 0 ] && [ ! -t 1 ]; then\n  " + quoted(real) +
                          " | sed -e 's/^\\(ps viewer: *\\).*/\\1mbhub_no_viewer/' -e 's/^\\(img viewer: *\\).*/\\1mbhub_no_viewer/'\nelse\n  exec " + quoted(real) + " \"$@\"\nfi\n");
  return dir;
}

bool Runner::start(const Workflow &workflow, const QVector<int> &chosen, const QString &folder, bool stop_at_error, QString *error) {
  QVector<int> nodes = chosen;
  std::sort(nodes.begin(), nodes.end());
  nodes.erase(std::unique(nodes.begin(), nodes.end()), nodes.end());
  if (process_ || nodes.isEmpty() || nodes.first() < 0 || nodes.last() >= workflow.nodes().size()) {
    *error = process_ ? "A run is in progress." : "There is nothing to run.";
    return false;
  }
  if (!QFileInfo(folder).isDir()) {
    *error = "The working folder does not exist: " + folder;
    return false;
  }
  const QString bash = findBash(QCoreApplication::applicationDirPath());
  if (bash.isEmpty()) {
#ifdef Q_OS_WIN
    *error = "bash was not found. It comes with the MB-System installer for Windows; the one of MSYS2 can be used as well if its folder is in the PATH.";
#else
    *error = "bash was not found.";
#endif
    return false;
  }
  const QStringList missing = missingPrograms(workflow, nodes);
  if (!missing.isEmpty()) {
    *error = "Not found on this computer: " + missing.join(", ") + ".\nSearched in: " + qEnvironmentVariable("PATH");
    return false;
  }
  token_ = QUuid::createUuid().toString(QUuid::Id128);
  script_ = std::make_unique<QTemporaryFile>(QDir::tempPath() + "/mbhub_XXXXXX.sh");
  const QByteArray text = runScript(workflow, nodes, stop_at_error, token_, other_texts_).toUtf8();
  if (!script_->open() || script_->write(text) != text.size() || !script_->flush()) {
    *error = "Cannot write a temporary file: " + script_->errorString();
    return false;
  }

  stop_at_error_ = stop_at_error;
  process_ = new QProcess(this);
  process_->setWorkingDirectory(folder);
  /* read once: on macOS each call may keep a copy until the end of the program */
  static const QProcessEnvironment start_environment = QProcessEnvironment::systemEnvironment();
  QProcessEnvironment env = start_environment;
  QString path = qEnvironmentVariable("PATH"); // the Hub itself may have extended it
  stand_ins_ = holds_plots_ ? makeStandIns() : nullptr;
  if (stand_ins_)
    path = stand_ins_->path() + QDir::listSeparator() + path;
  env.insert("PATH", path);
  env.insert("TERM", "dumb");
#ifdef Q_OS_WIN
  if (!env.contains("TMPDIR")) // /tmp may be in the folder of the installation, where nobody can write
    env.insert("TMPDIR", QDir::tempPath());
#else
  env.insert("PWD", folder);
#endif
  process_->setProcessEnvironment(env);
  nodes_ = workflow.nodes();
  last_ = nodes.last();
  current_ = -1;
  stopped_ = failed_ = false;
  pending_.clear();
  bytes_.clear();
  connect(process_, &QProcess::finished, this, &Runner::processEnded);
  if (!launch(bash, error)) {
    process_->disconnect(this);
    process_->deleteLater();
    process_ = nullptr;
    return false;
  }
  return true;
}

#ifdef Q_OS_UNIX

bool Runner::launch(const QString &bash, QString *error) {
  /* A terminal, because programs hold back their output when it goes to a pipe. */
  closeTerminal();
  terminal_ = posix_openpt(O_RDWR | O_NOCTTY);
  int side = -1;
  if (terminal_ >= 0 && grantpt(terminal_) == 0 && unlockpt(terminal_) == 0)
    side = ::open(ptsname(terminal_), O_RDWR | O_NOCTTY);
  if (side < 0) {
    *error = "Cannot open a terminal for the run.";
    closeTerminal();
    return false;
  }
  fcntl(terminal_, F_SETFD, FD_CLOEXEC);
  fcntl(side, F_SETFD, FD_CLOEXEC);
  fcntl(terminal_, F_SETFL, fcntl(terminal_, F_GETFL) | O_NONBLOCK);
  struct winsize size = {40, 120, 0, 0};
  ioctl(side, TIOCSWINSZ, &size);

  const bool passed_on = standard_input_ && isatty(0);
  if (passed_on) { // the other terminal shows already what is typed
    struct termios t;
    if (tcgetattr(side, &t) == 0) {
      t.c_lflag &= ~tcflag_t(ECHO);
      tcsetattr(side, TCSANOW, &t);
    }
  }

  /* above the numbers that dup2() below fills; closed when another program is started */
  int ends[2];
  if (pipe(ends) == 0) {
    for (int k = 0; k < 2; k++) {
      go_[k] = fcntl(ends[k], F_DUPFD_CLOEXEC, 20);
      ::close(ends[k]);
    }
  }
  if (go_[0] < 0 || go_[1] < 0) {
    *error = "Cannot open a pipe for the run.";
    ::close(side);
    closeTerminal();
    return false;
  }

  process_->setProcessChannelMode(QProcess::ForwardedChannels);
  process_->setInputChannelMode(QProcess::ForwardedInputChannel);
  process_->setChildProcessModifier([side, go = go_[0], keep = standard_input_ && !passed_on] {
    setsid(); // its own group, so that stop() reaches every program of the run
    /* Without this, plots that the script opened (viewer file.ps &) would close with the end of
     * bash, the first process of this terminal. In the terminal of the user the shell stays. */
    ::signal(SIGHUP, SIG_IGN);
    if (!keep)
      dup2(side, 0);
    dup2(side, 1);
    dup2(side, 2);
    dup2(go, 8);
  });
  process_->start(bash, {script_->fileName()});
  const bool started = process_->waitForStarted(5000);
  ::close(side);
  if (!started) {
    *error = "bash could not be started: " + process_->errorString();
    closeTerminal();
    return false;
  }
  pid_ = process_->processId();
  notifier_ = new QSocketNotifier(terminal_, QSocketNotifier::Read, this);
  connect(notifier_, &QSocketNotifier::activated, this, &Runner::readTerminal);
  if (passed_on) {
    typed_ = new QSocketNotifier(0, QSocketNotifier::Read, this);
    connect(typed_, &QSocketNotifier::activated, this, &Runner::passInput);
  }
  return true;
}

void Runner::readTerminal() {
  char buffer[65536];
  const ssize_t n = ::read(terminal_, buffer, sizeof(buffer));
  if (n > 0)
    take(decode(buffer, n));
  else if (n == 0 || (errno != EAGAIN && errno != EINTR)) { // no program holds it any more
    if (notifier_)
      notifier_->setEnabled(false);
  }
}

void Runner::passInput() {
  if (tcgetpgrp(0) != getpgrp()) { // in the background: reading would stop this process
    typed_->setEnabled(false);
    QTimer::singleShot(500, typed_, [this] { typed_->setEnabled(true); });
    return;
  }
  char buffer[4096];
  const ssize_t n = ::read(0, buffer, sizeof(buffer));
  if (n > 0)
    sendInput(QString::fromUtf8(buffer, n));
  else if (n == 0) // Ctrl-D
    sendInput(QString(QChar(4)));
  else if (errno != EAGAIN && errno != EINTR)
    typed_->setEnabled(false);
}

void Runner::closeTerminal() {
  delete notifier_;
  notifier_ = nullptr;
  if (terminal_ >= 0)
    ::close(terminal_);
  terminal_ = -1;
  for (int &end : go_) {
    if (end >= 0)
      ::close(end);
    end = -1;
  }
}

void Runner::answer(const char *word) {
  if (::write(go_[1], word, strlen(word)) < 0)
    stop();
}

void Runner::signalAll(int signal) {
  if (pid_ > 0)
    ::kill(pid_t(-pid_), signal);
}

void Runner::stop() {
  if (!process_ || stopped_)
    return;
  stopped_ = true;
  stop_clock_.start();
  signalAll(SIGTERM);
  QTimer::singleShot(3000, process_, [this] { signalAll(SIGKILL); });
}

void Runner::sendInput(const QString &text) {
  if (!process_ || terminal_ < 0)
    return;
  const QByteArray data = text.toUtf8();
  if (::write(terminal_, data.constData(), size_t(data.size())) < 0)
    emit output("\n[the input could not be sent]\n");
}

#else

/* Without a terminal: the programs write into a pipe, and what they hold back comes when they end or have
 * enough for a block. The pseudo console of Windows would show it at once, but it draws a screen and
 * changes the text for that, so the messages of errors in it could not be relied on. */
bool Runner::launch(const QString &bash, QString *error) {
  SECURITY_ATTRIBUTES inherited = {sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  HANDLE go = nullptr, answers = nullptr;
  closeTerminal();
  job_ = CreateJobObjectW(nullptr, nullptr); // holds all programs of the run, so that stop() reaches them
  if (!job_ || !CreatePipe(&go, &answers, &inherited, 0)) {
    *error = "Cannot open a pipe for the run.";
    closeTerminal();
    return false;
  }
  answers_ = answers;
  SetHandleInformation(answers, HANDLE_FLAG_INHERIT, 0);
  process_->setProcessChannelMode(QProcess::MergedChannels);
  if (standard_input_)
    process_->setInputChannelMode(QProcess::ForwardedInputChannel);
  process_->setCreateProcessArgumentsModifier([go](QProcess::CreateProcessArguments *a) { a->startupInfo->hStdError = go; });
  /* it comes in many small pieces: each on its own would keep the window busy */
  gather_ = new QTimer(process_);
  gather_->setSingleShot(true);
  connect(gather_, &QTimer::timeout, this, &Runner::readTerminal);
  connect(process_, &QProcess::readyRead, gather_, [this] {
    if (!gather_->isActive())
      gather_->start(10);
  });
  process_->start(bash, {script_->fileName()});
  const bool started = process_->waitForStarted(5000);
  CloseHandle(go);
  HANDLE program = started ? OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, DWORD(process_->processId())) : nullptr;
  const bool held = program && AssignProcessToJobObject(job_, program);
  if (program)
    CloseHandle(program);
  if (!held) {
    *error = started ? QString("The programs of the run could not be held together.") : "bash could not be started: " + process_->errorString();
    closeTerminal(); // bash ends, no answer comes
    process_->waitForFinished(1000);
    return false;
  }
  answer("go\n");
  return true;
}

void Runner::readTerminal() {
  if (!process_)
    return;
  const QByteArray data = process_->read(65536);
  take(decode(data.constData(), data.size()));
  if (process_ && process_->bytesAvailable() > 0)
    gather_->start(0);
}

void Runner::closeTerminal() {
  for (void **handle : {&answers_, &job_}) {
    if (*handle)
      CloseHandle(*handle);
    *handle = nullptr;
  }
}

void Runner::answer(const char *word) {
  DWORD written = 0;
  if (!WriteFile(answers_, word, DWORD(strlen(word)), &written, nullptr))
    stop();
}

void Runner::endAll() {
  if (job_)
    TerminateJobObject(job_, 1);
}

/* Windows has no signal that asks a program to end */
void Runner::stop() {
  if (!process_ || stopped_)
    return;
  stopped_ = true;
  endAll();
}

void Runner::sendInput(const QString &text) {
  if (!process_)
    return;
  emit output(text); // a terminal shows what is typed
  process_->write(text.toUtf8());
}

#endif

void Runner::processEnded(int code, QProcess::ExitStatus status) {
#ifdef Q_OS_UNIX
  /* bash ends at once when it is stopped, a program may need longer or not listen */
  if (stopped_ && stop_clock_.elapsed() < 5000 && (::kill(pid_t(-pid_), 0) == 0 || errno == EPERM)) { // EPERM: they are ending
    QTimer::singleShot(50, process_, [this, code, status] { processEnded(code, status); });
    return;
  }
  /* what is still in the terminal; a program in the background may keep it open */
  char buffer[65536];
  ssize_t n;
  int blocks = 0;
  while (blocks++ < 1000 && (n = ::read(terminal_, buffer, sizeof(buffer))) > 0)
    take(decode(buffer, n));
  delete typed_;
  typed_ = nullptr;
  pid_ = 0;
#else
  while (process_->bytesAvailable() > 0)
    readTerminal();
  gather_->stop();
#endif
  if (!pending_.isEmpty()) {
    const QString rest = pending_;
    pending_.clear();
    emit output(rest.section(QChar(27), 0, 0));
  }
  process_->deleteLater();
  process_ = nullptr;
  if (current_ >= 0) // exit, set -e or a signal inside the node
    endNode(status == QProcess::CrashExit ? 128 : code, QString(), true);
  script_.reset();
  emit finished(!stopped_ && !failed_ && code == 0 && status == QProcess::NormalExit, stopped_);
}

/* Not QStringDecoder: if a block ends inside of a character that is not completed (binary data,
 * Latin-1 text), it also drops the first byte of the next block, which may begin a report. */
QString Runner::decode(const char *data, qsizetype size) {
  bytes_.append(data, size);
  qsizetype end = bytes_.size();
  for (qsizetype back = 1; back <= qMin(qsizetype(3), bytes_.size()); back++) {
    const uchar c = uchar(bytes_[bytes_.size() - back]);
    if ((c & 0xc0) == 0x80)
      continue; // inside of a character
    if (back < (c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 1))
      end -= back;
    break;
  }
  const QString text = QString::fromUtf8(bytes_.constData(), end);
  bytes_.remove(0, end);
  return text;
}

/* separates the reports from the output and removes other terminal commands */
void Runner::take(const QString &text) {
  static const QRegularExpression escape("\\x1b(?:\\][^\\x07\\x1b]*(?:\\x07|\\x1b\\\\)|\\[[0-?]*[ -/]*[@-~]|[()][0-9A-Za-z]|[=>78cDEHM])");
  pending_ += text;
  const QString start = "\x1b]mbhub;" + token_ + ";";
  qsizetype from = 0;
  while (from < pending_.size()) {
    const qsizetype at = pending_.indexOf(QChar(27), from);
    QString plain = pending_.mid(from, at < 0 ? -1 : at - from);
    from += plain.size();
    bool held = false;
    if (at < 0 && plain.endsWith('\r')) { // \n may follow in the next block
      plain.chop(1);
      held = true;
    }
    plain.replace("\r\n", "\n").remove(QChar(7));
    if (!plain.isEmpty()) {
      emit output(plain);
      if (current_ >= 0)
        readLines(plain);
    }
    if (at < 0) {
      pending_ = held ? "\r" : "";
      return;
    }
    const QRegularExpressionMatch m = escape.match(pending_, from, QRegularExpression::PartialPreferCompleteMatch,
                                                   QRegularExpression::AnchorAtOffsetMatchOption);
    if (m.hasPartialMatch() && pending_.size() - from < 5000)
      break; // the rest comes in the next block
    if (!m.hasMatch()) {
      from++; // no terminal command
      continue;
    }
    if (m.capturedView().startsWith(start))
      report(m.captured().mid(start.size()).chopped(1).split(';'));
    from += m.capturedLength();
  }
  pending_.remove(0, from);
}

void Runner::report(const QStringList &f) {
  if (f.value(0) == "start") {
    current_ = f.value(1).toInt();
    node_start_ = QDateTime::currentDateTime();
    clock_.start();
    line_.clear();
    complaint_.clear();
    gave_up_ = crashed_ = behind_ = false;
    locked_ = 0;
    emit nodeStarted(current_);
    if (process_ && other_texts_.contains(current_)) // bash waits for it
      answer(use_other_ && use_other_(current_) ? "other\n" : "go\n");
  }
  else if (f.value(0) == "end" && f.value(1).toInt() == current_)
  {
    int crash = 0;
    for (const QString &code : f.value(3).split(' '))
      if (code.toInt() > 128 && code.toInt() != 128 + 13 && !signalName(code.toInt()).isEmpty()) // 13: it wrote to a pipe that was closed
        crash = code.toInt();
    endNode(f.value(2).toInt(), f.mid(4).join(';'), false, crash);
  }
}

void Runner::endNode(int code, const QString &folder, bool script_ended, int crash_code) {
  const int node = current_;
  current_ = -1;
  NodeResult r;
  r.exit_code = code;
  r.milliseconds = clock_.elapsed();
  readLines("\n"); // the last line may have no end
  r.state = stopped_ ? NodeState::Stopped : code != 0 ? NodeState::Failed : NodeState::Done;
  /* only of a single MB-System command: in a script or a list of commands the rest may be good */
  const bool one_program = nodes_[node].kind != NodeKind::Shell && nodes_[node].command.startsWith("mb");
  if (r.state == NodeState::Done && script_ended && node != last_) {
    r.state = NodeState::Warning;
    r.message = "the script ended here (exit); the steps after it did not run";
  }
  if (r.state == NodeState::Failed) {
    const QString signal = signalName(code);
    r.message = !signal.isEmpty() ? signal
                : crash_code != 0 ? "failed: a program in it " + signalName(crash_code)
                                  : QString("ended with error %1").arg(code) + (complaint_.isEmpty() ? "" : ": " + complaint_);
    if (!script_ended && tidiesUp(nodes_[node])) { // with set -e bash ends there
      r.state = NodeState::Warning;
      r.message += "; the run goes on after " + nodes_[node].command;
    }
    else
      failed_ = true;
  }
  if (r.state == NodeState::Done && crash_code != 0) {
    r.state = NodeState::Failed;
    r.message = "a program in it " + signalName(crash_code);
  }
  if (r.state == NodeState::Done && !complaint_.isEmpty()) {
    r.state = crashed_ || (gave_up_ && one_program) ? NodeState::Failed : NodeState::Warning;
    r.message = "reported a problem: " + complaint_;
  }
  if (r.state == NodeState::Done && locked_ > 0) {
    r.state = NodeState::Warning;
    r.message = (locked_ == 1 ? QString("left out one file that is locked") : QString("left out %1 files that are locked").arg(locked_)) +
                "; if no other program works on it, \"mbdatalist --unlock\" removes the lock";
  }
  /* some programs report success although a file was not written */
  if (r.state == NodeState::Done && !folder.isEmpty())
    for (const Pin &p : nodes_[node].outputs) {
      if (!p.certain || p.file.contains(QRegularExpression("[*?$]| in ")))
        continue;
      const QFileInfo file(QDir(folder), p.file);
      if (!file.exists() || file.size() == 0) {
        r.message = file.exists() ? "wrote nothing into " + p.file : "did not write " + p.file;
        if (one_program)
          r.state = NodeState::Failed;
      }
      else if (file.lastModified() < node_start_.addSecs(-2))
        r.message = "did not write " + p.file + " again; the file is older";
      if (!r.message.isEmpty()) {
        if (r.state != NodeState::Failed)
          r.state = NodeState::Warning;
        break;
      }
    }
  /* swath files are here, but none of those the step makes: mbprocess, for one, skips files
   * without a parameter file and does not say so */
  if (r.state == NodeState::Done && !folder.isEmpty()) {
    auto exist = [&folder](const QString &pattern) { return !QDir(folder).entryList({pattern}, QDir::Files).isEmpty(); };
    for (const Pin &p : nodes_[node].outputs)
      if (p.main && p.file.startsWith("*p.mb") && !exist(p.file) && exist("*" + p.file.mid(2))) {
        r.state = NodeState::Warning;
        r.message = "wrote no " + p.file + " file";
        if (nodes_[node].command == "mbprocess")
          r.message += "; mbprocess skips files without a parameter file (.par), so later steps use the unprocessed data";
      }
  }
  failed_ = failed_ || r.state == NodeState::Failed;
  if (stop_at_error_ && !script_ended && !tidiesUp(nodes_[node]))
    answer(r.state == NodeState::Failed ? "stop\n" : "go\n");
  emit nodeFinished(node, r);
}

} // namespace hub
