/*--------------------------------------------------------------------
 *    The MB-system:  hub_script.h  26/12/2026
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
/* The bash script of a workflow: statements and words, with the text of the file kept complete. */
#ifndef HUB_SCRIPT_H_
#define HUB_SCRIPT_H_

#include <QString>
#include <QVector>

namespace hub {

/* stands for a $ that bash would expand, in Word::pattern */
constexpr QChar kExpansion(0xE000);

struct Word {
  QString before;       // blanks and line continuations between it and the word before
  QString raw;          // as written, with quotes
  QString value;        // without quotes, variables not replaced
  QString pattern;      // as value, with kExpansion for each active $
  bool expands = false; // bash changes it: variable, command substitution, wildcard
};

enum class StatementKind { Command, Assignment, Shell };

/* at the start of each line of a step that is switched off: a comment for bash */
inline const QString kOffMark = QStringLiteral("#off# ");

/* a line of its own that begins a zone, followed by its name: a comment for bash */
inline const QString kZoneMark = QStringLiteral("#zone# ");
/* ends a zone before the next one begins */
inline const QString kZoneEnd = QStringLiteral("#zone end#");
/* the name if the line begins a zone, else empty */
QString zoneName(const QString &line);

struct Statement {
  StatementKind kind = StatementKind::Shell;
  bool off = false; // switched off: text is without the marks
  QString leading;  // blank lines and comments before it
  QString text;     // the statement itself
  QString trailing; // the end of its line
  int first_line = 0;
  int last_line = 0;
  QVector<Word> words; // Command and Assignment only
  /* > file, >> file or < file behind a command, as written and the names */
  QString redirection;
  Word output, input;
  /* the text as it stands in the file */
  QString written() const { return off ? kOffMark + QString(text).replace('\n', '\n' + kOffMark) : text; }
};

struct Script {
  QVector<Statement> statements;
  QString tail; // what follows the last statement
  /* the text of the file, unchanged */
  QString text() const;
};

/* Every character of the text ends up in the script, so text() returns it unchanged.
 * at_most: stop after so many statements; the rest is missing then.
 * What is not a plain command or assignment becomes a Shell statement. */
Script parseScript(const QString &text, int at_most = -1);

/* The name of the program that the first line of the script asks for (#!/bin/csh) if bash cannot stand in
 * for it; else empty. Scripts for sh and dash also run in bash. */
QString otherShell(const QString &text);

/* the word at the start of the text; *length (optional) = characters used */
Word readWord(const QString &text, int start = 0, int *length = nullptr);

/* The text as one bash word: unchanged if it is one already, else in double quotes.
 * A $ keeps its meaning, so that settings can be used. */
QString quotedWord(const QString &text);

} // namespace hub

#endif
