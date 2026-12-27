/*--------------------------------------------------------------------
 *    The MB-system:  hub_script.cc  26/12/2026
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

#include "hub_script.h"

#include <QRegularExpression>
#include <QSet>
#include <QStringList>

namespace hub {

namespace {

/* past a ( or { that opens at i, with quotes and nested pairs */
int skipPair(const QString &t, int i, QChar open, QChar close) {
  int depth = 0;
  while (i < t.size()) {
    const QChar c = t[i];
    if (c == '\\') {
      i += 2;
      continue;
    }
    if (c == '\'') {
      const int e = t.indexOf('\'', i + 1);
      i = e < 0 ? t.size() : e + 1;
      continue;
    }
    if (c == '"') {
      i++;
      while (i < t.size() && t[i] != '"')
        i += t[i] == '\\' ? 2 : 1;
      i++;
      continue;
    }
    if (c == open)
      depth++;
    else if (c == close && --depth == 0)
      return i + 1;
    i++;
  }
  return t.size();
}

bool endsWord(QChar c) { return QStringLiteral(" \t\n;&|<>()").contains(c); }

/* an active $ or ` at i: add it to the word, return the position after it */
int readExpansion(const QString &t, int i, Word *w) {
  int e = i + 1;
  if (t[i] == '`') {
    while (e < t.size() && t[e] != '`')
      e += t[e] == '\\' ? 2 : 1;
    e++;
  }
  else if (e < t.size() && (t[e] == '(' || t[e] == '{'))
    e = skipPair(t, e, t[e], t[e] == '(' ? ')' : '}');
  e = qMin(e, int(t.size()));
  w->expands = true;
  w->value += t.mid(i, e - i);
  w->pattern += kExpansion + t.mid(i + 1, e - i - 1);
  return e;
}

void add(Word *w, const QString &s) {
  w->value += s;
  w->pattern += s;
}

const QRegularExpression &assignment() {
  static const QRegularExpression re("^[A-Za-z_][A-Za-z0-9_]*=");
  return re;
}

/* 2> and the like are left to bash */
bool isNumber(const QString &text) {
  static const QRegularExpression re("^[0-9]+$");
  return re.match(text).hasMatch();
}

struct Scan {
  int end = 0;
  bool complex = false;
  QVector<Word> words;
  int redirection = -1; // where > file starts
  Word output, input;
};

/* one statement from start to its end; compound commands (if, case, loops, functions) as a whole */
Scan scanStatement(const QString &t, int start) {
  static const QSet<QString> goes_on = {"then", "do", "else", "elif", "!", "time"};
  Scan s;
  QStringList closers, heredocs;
  bool at_command = true, open_operator = false;
  QChar redirect; // < or >: the next word is its file
  int i = start, word_end = start;
  const int n = t.size();
  while (i < n) {
    const QChar c = t[i];
    const QChar next = i + 1 < n ? t[i + 1] : QChar();
    if (c == ' ' || c == '\t')
      i++;
    else if (c == '\\' && next == '\n')
      i += 2;
    else if (c == '#') {
      if (closers.isEmpty() && !open_operator && heredocs.isEmpty())
        break;
      while (i < n && t[i] != '\n')
        i++;
    }
    else if (c == '\n') {
      if (closers.isEmpty() && !open_operator && heredocs.isEmpty())
        break;
      i++;
      while (!heredocs.isEmpty()) {
        const QString mark = heredocs.takeFirst();
        while (i < n) {
          int e = t.indexOf('\n', i);
          if (e < 0)
            e = n;
          QString line = t.mid(i, e - i);
          i = qMin(e + 1, n);
          while (line.startsWith('\t'))
            line.remove(0, 1);
          if (line == mark)
            break;
        }
        if (heredocs.isEmpty() && closers.isEmpty()) {
          if (i > start && t[i - 1] == '\n')
            i--; // the end of the line stays outside the statement
          s.end = i;
          return s;
        }
      }
      at_command = true;
    }
    else if (c == ';') {
      if (closers.isEmpty())
        break;
      i++;
      at_command = true;
    }
    else if (c == '&' && next == '>') { // &> file
      s.complex = true;
      i += 2;
    }
    else if (c == '&' || c == '|') {
      s.complex = true;
      i++;
      if (next == c)
        i++;
      else if (c == '&') { // in the background: ends the statement
        if (closers.isEmpty())
          break;
        at_command = true;
        continue;
      }
      open_operator = at_command = true;
    }
    else if ((c == '>' || (c == '<' && next != '>')) && !QStringLiteral("<&(|").contains(next.isNull() ? QChar(' ') : next) &&
             redirect.isNull() && !s.words.isEmpty() && !(word_end == i && isNumber(s.words.last().raw))) {
      if (s.redirection < 0)
        s.redirection = word_end;
      redirect = c;
      i += next == '>' ? 2 : 1;
    }
    else if (c == '<' || c == '>') {
      s.complex = true;
      i++;
      if (c == '<' && next == '<') {
        i++;
        if (i < n && t[i] == '<')
          i++;
        else {
          if (i < n && t[i] == '-')
            i++;
          while (i < n && (t[i] == ' ' || t[i] == '\t'))
            i++;
          int used = 0;
          heredocs << readWord(t, i, &used).value;
          i += used;
        }
      }
      else if (i < n && (t[i] == '>' || t[i] == '&'))
        i++;
    }
    else if (c == '(') {
      s.complex = true;
      closers << ")";
      i++;
      at_command = true;
    }
    else if (c == ')') {
      s.complex = true;
      i++;
      at_command = true;
      if (!closers.isEmpty() && closers.last() == ")") {
        closers.removeLast();
        if (s.words.size() == 1 && closers.isEmpty())
          open_operator = true; // name(): the body follows
      }
    }
    else {
      int used = 0;
      Word w = readWord(t, i, &used);
      w.before = t.mid(word_end, i - word_end);
      i += qMax(used, 1);
      word_end = i;
      open_operator = false;
      if (!redirect.isNull()) {
        (redirect == '>' ? s.output : s.input) = w;
        redirect = QChar();
        continue;
      }
      if (s.redirection >= 0) // a further argument behind the file
        s.complex = true;
      s.words << w;
      if (!at_command)
        continue;
      if (!closers.isEmpty() && w.raw == closers.last()) {
        closers.removeLast();
        continue;
      }
      const QString closer = w.raw == "if" ? "fi"
                             : w.raw == "case" ? "esac"
                             : w.raw == "{" ? "}"
                             : QStringList{"for", "while", "until", "select"}.contains(w.raw) ? "done"
                                                                                               : "";
      if (!closer.isEmpty()) {
        s.complex = true;
        closers << closer;
        at_command = w.raw != "case" && w.raw != "for" && w.raw != "select";
      }
      else
        at_command = goes_on.contains(w.raw) || assignment().match(w.raw).hasMatch();
    }
  }
  s.end = qMin(i, n);
  if (!closers.isEmpty() || open_operator || !redirect.isNull())
    s.complex = true;
  while (s.end > start && (t[s.end - 1] == ' ' || t[s.end - 1] == '\t'))
    s.end--;
  return s;
}

StatementKind classify(const Scan &s) {
  /* they change the shell itself, so they are no programs that a node could start */
  static const QSet<QString> builtins = {".",     "alias", "cd",   "declare", "eval",  "exec",   "exit",   "export",
                                         "local", "popd",  "pushd", "read",   "return", "set",    "shift",  "source",
                                         "trap",  "typeset", "umask", "unalias", "unset", "wait"};
  if (s.complex || s.words.isEmpty())
    return StatementKind::Shell;
  const Word &first = s.words.first();
  if (assignment().match(first.raw).hasMatch())
    return s.words.size() == 1 && s.redirection < 0 ? StatementKind::Assignment : StatementKind::Shell;
  if (first.expands || builtins.contains(first.value))
    return StatementKind::Shell;
  return StatementKind::Command;
}

} // namespace

Word readWord(const QString &t, int start, int *length) {
  Word w;
  int i = start;
  const int n = t.size();
  while (i < n && !endsWord(t[i])) {
    const QChar c = t[i];
    if (c == '\\') {
      if (i + 1 < n && t[i + 1] != '\n')
        add(&w, t.mid(i + 1, 1));
      i += 2;
    }
    else if (c == '\'') {
      int e = t.indexOf('\'', i + 1);
      e = e < 0 ? n : e;
      add(&w, t.mid(i + 1, e - i - 1));
      i = e + 1;
    }
    else if (c == '"') {
      i++;
      while (i < n && t[i] != '"') {
        if (t[i] == '\\' && i + 1 < n && QStringLiteral("$`\"\\\n").contains(t[i + 1])) {
          if (t[i + 1] != '\n')
            add(&w, t.mid(i + 1, 1));
          i += 2;
        }
        else if (t[i] == '$' || t[i] == '`')
          i = readExpansion(t, i, &w);
        else
          add(&w, t.mid(i++, 1));
      }
      i++;
    }
    else if (c == '$' || c == '`')
      i = readExpansion(t, i, &w);
    else {
      if (QStringLiteral("*?[{").contains(c) || (c == '~' && i == start))
        w.expands = true;
      add(&w, t.mid(i++, 1));
    }
  }
  i = qMin(i, n);
  w.raw = t.mid(start, i - start);
  if (length)
    *length = i - start;
  return w;
}

/* A step that is switched off begins at this place, the start of a line. False: a comment like
 * others. *end: behind its last line. */
static bool readOff(const QString &t, int start, Statement *step, int *end) {
  QString plain;
  QVector<int> ends;
  for (int at = start; QStringView(t).mid(at).startsWith(kOffMark);) {
    const int stop = int(t.indexOf('\n', at));
    const int next = stop < 0 ? int(t.size()) : stop + 1;
    plain += QStringView(t).mid(at + kOffMark.size(), next - at - kOffMark.size());
    ends << next;
    at = next;
  }
  const Script s = parseScript(plain, 1);
  if (s.statements.isEmpty())
    return false;
  *step = s.statements.first();
  if (step->off || !step->leading.isEmpty() || step->kind == StatementKind::Assignment)
    return false;
  step->off = true;
  const int lines = int(step->text.count('\n'));
  if (lines >= ends.size())
    return false;
  *end = ends[lines];
  return step->written() + step->trailing == QStringView(t).mid(start, *end - start);
}

Script parseScript(const QString &t, int at_most) {
  Script script;
  const int n = t.size();
  int pos = 0, line = 1;
  while (true) {
    const int begin = pos;
    Statement off;
    int off_end = -1;
    while (pos < n) {
      if (t[pos].isSpace())
        pos++;
      else if (t[pos] == '#') {
        if ((pos == 0 || t[pos - 1] == '\n') && readOff(t, pos, &off, &off_end))
          break;
        while (pos < n && t[pos] != '\n')
          pos++;
      }
      else
        break;
    }
    if (pos >= n || at_most == script.statements.size()) {
      script.tail = t.mid(begin);
      return script;
    }
    if (off.off && off_end > pos) {
      off.leading = t.mid(begin, pos - begin);
      off.first_line = line + int(off.leading.count('\n'));
      off.last_line = off.first_line + int(off.text.count('\n'));
      line = off.last_line + int(off.trailing.count('\n'));
      pos = off_end;
      script.statements << off;
      continue;
    }
    Statement st;
    st.leading = t.mid(begin, pos - begin);
    Scan scan = scanStatement(t, pos);
    if (scan.end <= pos) // a character that starts nothing, e.g. a stray ;
      scan.end = pos + 1;
    st.text = t.mid(pos, scan.end - pos);
    st.kind = classify(scan);
    if (st.kind != StatementKind::Shell) {
      st.words = scan.words;
      st.input = scan.input;
      st.output = scan.output;
      if (scan.redirection >= 0)
        st.redirection = t.mid(scan.redirection, scan.end - scan.redirection);
    }
    pos = scan.end;
    const int rest = pos;
    while (pos < n && (t[pos] == ' ' || t[pos] == '\t'))
      pos++;
    if (pos < n && t[pos] == ';')
      pos++;
    else {
      if (pos < n && t[pos] == '#')
        while (pos < n && t[pos] != '\n')
          pos++;
      if (pos < n && t[pos] == '\n')
        pos++;
    }
    st.trailing = t.mid(rest, pos - rest);
    st.first_line = line + st.leading.count('\n');
    st.last_line = st.first_line + st.text.count('\n');
    line = st.last_line + st.trailing.count('\n');
    script.statements << st;
  }
}

QString zoneName(const QString &line) {
  const QString t = line.trimmed();
  return t.startsWith(kZoneMark) ? t.mid(kZoneMark.size()).simplified() : QString();
}

QString quotedWord(const QString &text) {
  auto isOne = [](const QString &x) {
    const Script s = parseScript("a " + x + " b");
    return s.statements.size() == 1 && s.statements[0].words.size() == 3 && s.statements[0].words[1].raw == x;
  };
  if (isOne(text))
    return text;
  QString t = text;
  t.replace('\\', "\\\\").replace('"', "\\\"").replace('`', "\\`");
  t = '"' + t + '"';
  if (!isOne(t)) // an open ${ or $(
    t.replace('$', "\\$");
  return t;
}

QString Script::text() const {
  QString t;
  for (const Statement &s : statements)
    t += s.leading + s.written() + s.trailing;
  return t + tail;
}

QString otherShell(const QString &text) {
  if (!text.startsWith("#!"))
    return {};
  /* also "#!/usr/bin/env -S tcsh -f" */
  for (const QString &word : text.section('\n', 0, 0).mid(2).simplified().split(' ', Qt::SkipEmptyParts)) {
    const QString name = word.section('/', -1);
    if (name == "env" || word.startsWith('-') || word.contains('='))
      continue;
    return name == "bash" || name == "sh" || name == "dash" ? QString() : name;
  }
  return {};
}

} // namespace hub
