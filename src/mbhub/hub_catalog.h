/*--------------------------------------------------------------------
 *    The MB-system:  hub_catalog.h  26/12/2026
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
/* The descriptions of the commands (catalogue/), and the options of a command as written in a script. */
#ifndef HUB_CATALOG_H_
#define HUB_CATALOG_H_

#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include "hub_script.h"

namespace hub {

enum class Takes { Nothing, Value, OptionalValue, JoinedValues };

enum class OptionStyle { Long, Short, Both };

struct Option {
  QString long_name;
  QString letters; // the same option in upper and lower case
  QString sub;     // GL for -MGL: one of the options behind the letter M
  Takes takes = Takes::Nothing;
  QString value;   // how the value is written: dx[/dy][/units][!]
  QString help;    // from the man page
  QStringList reads; // the numbers the program takes from the value: d/f, also bounds and spacing
  QString rule, rule_says; // or a pattern for the whole value, and what it means
  bool in_man = true;
  bool common = false;
  QString key() const { return long_name.isEmpty() ? letters.left(1) : long_name; }
  QString letter() const { return letters.isEmpty() ? QString() : "-" + letters.left(1) + sub; }
  /* as asked for; an option that has only one name shows that one */
  QString display(OptionStyle style = OptionStyle::Both) const;
  /* true if every word of the text is in the names, the value or the explanation */
  bool matches(const QString &text) const;
};

/* what is wrong with a value, variables replaced already; empty if nothing is known against it */
QString valueProblem(const Option &option, const QString &value);
/* a cell size that is one number: "200" as "200/200/meters", which all versions of the programs read */
QString completeValue(const Option &option, const QString &value);

/* one argument of a command; together they give back the same arguments as the script */
struct Argument {
  enum Form { Positional, Flag, Attached, Separate };
  Form form = Positional;
  QString key;       // of the option; empty if positional or unknown
  QString spelling;  // as written: --input, -I
  bool unknown = false; // looks like an option, not in the description
  bool grouped = false; // a further letter in the same word: the N of -VN
  Word value;
  QString before = " "; // the text before it, and between it and a separate value,
  QString gap = " ";    // so that line breaks stay as they are
};

struct Command {
  enum Parser { None, GetoptLong, MbGetopts };
  QString name;
  QString title;
  Parser parser = None;
  QVector<Option> options;     // what the program knows
  QVector<Option> sub_options; // -MGL, -MIT, ... behind a letter of a macro
  QJsonObject described;       // titles, files; empty if not written yet
  bool window = false;         // opens a window and ends when the user closes it
  bool repeatable = false;     // its options may be given several times

  const Option *option(const QString &key) const;
  /* the option of an argument, -MGL rather than -M; null if positional or unknown */
  const Option *optionOf(const Argument &argument) const;
  QVector<Argument> parse(const QVector<Word> &words) const; // words without the command
};

/* an argument as it is added to a script; the text of the value may need quotes */
Argument newArgument(const Option &option, const QString &value, OptionStyle style);
/* its place: after the last option, before the arguments without an option */
void addArgument(QVector<Argument> *arguments, const Argument &argument);
void removeArgument(QVector<Argument> *arguments, int index);

/* the start of a value that belongs to a key in a description: FILE: of parameter[FILE:] */
QString valueStart(const QString &key);

/* the text of a command written new from its arguments */
QString commandText(const QString &name, const QVector<Argument> &arguments);

class Catalog {
public:
  /* reads options/ and described/ below the directory (default: built in); messages go to *error */
  bool load(const QString &directory = ":/mbhub/catalogue", QString *error = nullptr);
  const Command *command(const QString &name) const;
  QStringList names() const;

private:
  QHash<QString, Command> commands_;
};

} // namespace hub

#endif
