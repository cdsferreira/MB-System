/*--------------------------------------------------------------------
 *    The MB-system:  hub_catalog.cc  26/12/2026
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

#include "hub_catalog.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>

namespace hub {

namespace {

/* the word without its first n characters, if quotes allow the cut */
bool cutWord(const Word &w, int n, Word *rest) {
  const QString prefix = w.value.left(n);
  if (w.raw.startsWith(prefix)) {
    *rest = readWord(w.raw.mid(n));
    return true;
  }
  const QChar q = w.raw.isEmpty() ? QChar() : w.raw[0];
  if ((q == '"' || q == '\'') && w.raw.mid(1).startsWith(prefix)) { // "-Ofile"
    *rest = readWord(q + w.raw.mid(1 + n));
    return true;
  }
  return false;
}

QVector<Argument> parseGetoptLong(const Command &cmd, const QVector<Word> &words) {
  QVector<Argument> args;
  auto positional = [&](const Word &w, bool unknown) {
    Argument a;
    a.before = w.before;
    a.value = w;
    a.unknown = unknown;
    args << a;
  };
  for (int i = 0; i < words.size(); i++) {
    const Word &w = words[i];
    if (w.value == "--") {
      for (; i < words.size(); i++)
        positional(words[i], false);
      break;
    }
    if (!w.value.startsWith('-') || w.value == "-") {
      positional(w, false);
      continue;
    }
    if (w.value.startsWith("--")) {
      const int eq = w.value.indexOf('=');
      const QString name = w.value.mid(2, eq < 0 ? -1 : eq - 2);
      const Option *found = nullptr;
      int matches = 0;
      for (const Option &o : cmd.options) { // getopt_long also takes an unambiguous beginning
        if (o.long_name == name) {
          found = &o;
          matches = 1;
          break;
        }
        if (!name.isEmpty() && o.long_name.startsWith(name)) {
          found = &o;
          matches++;
        }
      }
      Argument a;
      a.spelling = "--" + name;
      a.before = w.before;
      if (matches != 1 || (eq >= 0 && (found->takes == Takes::Nothing || !cutWord(w, eq + 1, &a.value)))) {
        positional(w, true);
        continue;
      }
      a.key = found->key();
      if (eq >= 0)
        a.form = Argument::Attached;
      else if (found->takes == Takes::Value && i + 1 < words.size()) {
        a.form = Argument::Separate;
        a.value = words[++i];
        a.gap = a.value.before;
      }
      else
        a.form = Argument::Flag;
      args << a;
      continue;
    }
    QVector<Argument> group;
    bool good = true;
    for (int k = 1; k < w.value.size() && good; k++) {
      const Option *o = nullptr;
      for (const Option &x : cmd.options)
        if (x.letters.contains(w.value[k]))
          o = &x;
      Argument a;
      a.spelling = QString("-") + w.value[k];
      a.before = w.before;
      a.grouped = k > 1;
      if (!o) {
        good = false;
        break;
      }
      a.key = o->key();
      a.form = Argument::Flag;
      if (o->takes == Takes::Value) {
        if (k + 1 < w.value.size()) {
          a.form = Argument::Attached;
          good = cutWord(w, k + 1, &a.value);
          k = w.value.size();
        }
        else if (i + 1 < words.size()) {
          a.form = Argument::Separate;
          a.value = words[++i];
          a.gap = a.value.before;
        a.gap = a.value.before;
        }
      }
      group << a;
    }
    if (good)
      args += group;
    else
      positional(w, true);
  }
  return args;
}

/* MBGetopts of the macros: ends at the first word that is no option */
QVector<Argument> parseMbGetopts(const Command &cmd, const QVector<Word> &words) {
  auto find = [&](QChar c) -> const Option * {
    for (const Option &o : cmd.options)
      if (o.letters.contains(c))
        return &o;
    return nullptr;
  };
  QVector<Argument> args;
  int i = 0;
  for (; i < words.size() && words[i].value.size() > 1 && words[i].value[0] == '-'; i++) {
    const Word &w = words[i];
    QVector<Argument> group;
    bool good = true;
    int next = i;
    for (int k = 1; k < w.value.size() && good; k++) {
      const Option *o = find(w.value[k]);
      if (!o) {
        good = false;
        break;
      }
      Argument a;
      a.spelling = QString("-") + w.value[k];
      a.before = w.before;
      a.grouped = k > 1;
      a.key = o->key();
      a.form = Argument::Flag;
      if (o->takes != Takes::Nothing) {
        if (k + 1 < w.value.size()) {
          a.form = Argument::Attached;
          good = cutWord(w, k + 1, &a.value);
          k = w.value.size();
        }
        else if (i + 1 < words.size()) {
          const QString &v = words[i + 1].value;
          const bool is_option = v.size() > 1 && v[0] == '-' && find(v[1]);
          if (o->takes != Takes::OptionalValue || !is_option) {
            a.form = Argument::Separate;
            a.value = words[i + 1];
            a.gap = a.value.before;
            next = i + 1;
          }
        }
      }
      group << a;
    }
    if (good)
      args += group;
    else {
      Argument a;
      a.before = w.before;
      a.value = w;
      a.unknown = true;
      args << a;
      next = i;
    }
    i = next;
  }
  for (; i < words.size(); i++) {
    Argument a;
    a.before = words[i].before;
    a.value = words[i];
    args << a;
  }
  return args;
}

QJsonObject readObject(const QString &path, QString *error) {
  QFile f(path);
  QJsonParseError e;
  if (!f.open(QIODevice::ReadOnly)) {
    if (error)
      *error = path + ": " + f.errorString();
    return {};
  }
  const QJsonDocument d = QJsonDocument::fromJson(f.readAll(), &e);
  if (!d.isObject() && error)
    *error = path + ": " + e.errorString();
  return d.object();
}

} // namespace

QString Option::display(OptionStyle style) const {
  if (long_name.isEmpty() || (style == OptionStyle::Short && !letters.isEmpty()))
    return letter();
  return style != OptionStyle::Both || letters.isEmpty() ? "--" + long_name : "--" + long_name + ", " + letter();
}

bool Option::matches(const QString &text) const {
  const QString all = display() + ' ' + value + ' ' + help;
  for (const QString &word : text.split(' ', Qt::SkipEmptyParts)) {
    /* -A and -a are the same for most programs, but in "-a" the case would hide it */
    if (!all.contains(word, Qt::CaseInsensitive))
      return false;
  }
  return true;
}

const Option *Command::option(const QString &key) const {
  for (const Option &o : options)
    if (o.key() == key)
      return &o;
  return nullptr;
}

const Option *Command::optionOf(const Argument &a) const {
  const Option *o = option(a.key);
  if (!o)
    return nullptr;
  const Option *sub = nullptr;
  for (const Option &x : sub_options)
    if (x.letters == o->letters && a.value.value.startsWith(x.sub)) {
      sub = &x;
      break;
    }
  if (!sub)
    return o;
  /* -MGQ100:GU holds two of them: show it as -M */
  for (const QString &part : a.value.value.split(':').mid(1))
    for (const Option &x : sub_options)
      if (x.letters == o->letters && part.startsWith(x.sub))
        return o;
  return sub;
}

QVector<Argument> Command::parse(const QVector<Word> &words) const {
  if (parser == GetoptLong)
    return parseGetoptLong(*this, words);
  if (parser == MbGetopts)
    return parseMbGetopts(*this, words);
  QVector<Argument> args;
  for (const Word &w : words) {
    Argument a;
    a.before = w.before;
    a.value = w;
    args << a;
  }
  return args;
}

Argument newArgument(const Option &option, const QString &value, OptionStyle style) {
  Argument a;
  a.key = option.key();
  const bool long_form = !option.long_name.isEmpty() && (style != OptionStyle::Short || option.letters.isEmpty());
  a.spelling = long_form ? "--" + option.long_name : "-" + option.letters.left(1);
  const bool has_value = !option.sub.isEmpty() || option.takes == Takes::Value || option.takes == Takes::JoinedValues ||
                         (option.takes == Takes::OptionalValue && !value.isEmpty());
  if (!has_value) {
    a.form = Argument::Flag;
    return a;
  }
  a.value = readWord(option.sub + (option.sub.isEmpty() || !value.isEmpty() ? quotedWord(value) : QString()));
  a.form = !long_form && a.value.value.isEmpty() ? Argument::Separate : Argument::Attached; // -I "" and not -I""
  return a;
}

void addArgument(QVector<Argument> *arguments, const Argument &argument) {
  int at = argument.key.isEmpty() ? int(arguments->size()) : 0;
  for (int i = 0; i < arguments->size(); i++)
    if (!(*arguments)[i].key.isEmpty())
      at = qMax(at, i + 1);
  arguments->insert(at, argument);
}

void removeArgument(QVector<Argument> *arguments, int index) {
  const Argument gone = arguments->takeAt(index);
  if (!gone.grouped && index < arguments->size() && (*arguments)[index].grouped) { // -VN without V: -N
    (*arguments)[index].grouped = false;
    (*arguments)[index].before = gone.before;
  }
}

QString commandText(const QString &name, const QVector<Argument> &arguments) {
  QString t = name;
  for (const Argument &a : arguments) {
    t += a.grouped ? a.spelling.mid(1) : a.before + a.spelling;
    if (a.form == Argument::Attached && a.spelling.startsWith("--"))
      t += "=";
    if (a.form == Argument::Separate)
      t += a.gap;
    if (a.form != Argument::Flag)
      t += a.value.raw;
  }
  return t;
}

QString valueProblem(const Option &option, const QString &given) {
  static const QString whole = "[+-]?\\d+", number = "[+-]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][+-]?\\d+)?",
                       degrees = number + "(?::" + number + "){0,2}[WESNwesn]?";
  const QString value = given.trimmed();
  auto fits = [&value](const QString &pattern) {
    return QRegularExpression(QRegularExpression::anchoredPattern(pattern)).match(value).hasMatch();
  };
  if (option.takes == Takes::Value && value.isEmpty())
    return "it needs a value";
  if (value.isEmpty() || (option.reads.isEmpty() && option.rule.isEmpty()))
    return {};
  if (!option.rule.isEmpty())
    return fits(option.rule) ? QString() : '"' + value + "\" is not " + option.rule_says;
  for (const QString &form : option.reads) {
    QString pattern;
    if (form == "bounds")
      pattern = degrees + "(?:/" + degrees + "){3}/?";
    else if (form == "spacing")
      pattern = number + "(?:/" + number + ")?(?:/?[A-Za-z][^/]*)?/?!?";
    else { // the programs also take the first numbers alone
      int open = 0;
      for (const QChar c : form)
        if (c == 'd' || c == 'f')
          pattern += c == 'd' ? whole : number;
        else {
          pattern += QString("(?:") + c;
          open++;
        }
      for (; open > 0; open--)
        pattern += ")?";
      pattern += "/?";
    }
    if (fits(pattern))
      return {};
  }
  const QString form = option.reads.first();
  const QString wanted = form == "d"         ? "a whole number"
                         : form == "f"       ? "a number"
                         : form == "bounds"  ? "west/east/south/north"
                         : form == "spacing" ? "a cell size such as 50/50/meters"
                         : form.contains('f') ? "numbers"
                                              : "whole numbers";
  return '"' + value + "\" is not " + wanted + (option.value.contains(QRegularExpression("[/:,]")) ? " in the form " + option.value : "");
}

QString completeValue(const Option &option, const QString &value) {
  static const QRegularExpression one("^\\s*((?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][+-]?\\d+)?)\\s*(!?)\\s*$");
  const QRegularExpressionMatch m = one.match(value);
  if (!option.reads.contains("spacing") || !m.hasMatch())
    return value;
  return m.captured(1) + '/' + m.captured(1) + "/meters" + m.captured(2);
}

bool Catalog::load(const QString &directory, QString *error) {
  commands_.clear();
  const QDir dir(directory + "/options");
  const QStringList files = dir.entryList({"*.json"}, QDir::Files, QDir::Name);
  if (files.isEmpty() && error)
    *error = dir.path() + ": no command descriptions";
  for (const QString &file : files) {
    const QJsonObject o = readObject(dir.filePath(file), error);
    if (o.isEmpty())
      return false;
    Command c;
    c.name = o["command"].toString();
    c.title = o["summary"].toString();
    c.window = o["window"].toBool();
    const QString described = directory + "/described/" + file;
    if (QFile::exists(described)) {
      c.described = readObject(described, error);
      if (c.described.isEmpty())
        return false;
      c.title = c.described.value("title").toString();
    }
    /* value() and not [], which would add the name to the object */
    c.repeatable = c.described.value("repeatable").toBool();
    const QString parser = o["parser"].toString();
    c.parser = parser == "getopt_long" ? Command::GetoptLong : parser == "mbgetopts" ? Command::MbGetopts : Command::None;
    const QJsonArray common = c.described.value("common").toArray();
    for (const QJsonValue &v : o["options"].toArray()) {
      Option x;
      x.long_name = v["long"].toString();
      x.letters = v["short"].toString();
      const QString takes = v["argument"].toString();
      x.takes = takes == "required"   ? Takes::Value
                : takes == "optional" ? Takes::OptionalValue
                : takes == "join"     ? Takes::JoinedValues
                                      : Takes::Nothing;
      x.value = v["value"].toString();
      x.help = v["help"].toString();
      for (const QJsonValue &r : v["reads"].toArray())
        x.reads << r.toString();
      x.rule = v["rule"].toObject().value("pattern").toString();
      x.rule_says = v["rule"].toObject().value("says").toString();
      x.in_man = v["in_man"].toBool(true);
      x.common = common.contains(x.key());
      c.options << x;
      for (const QJsonValue &s : v["sub"].toArray()) {
        Option y = x;
        y.sub = s["name"].toString();
        y.value = s["value"].toString();
        y.help = s["help"].toString();
        y.common = false;
        c.sub_options << y;
      }
    }
    commands_.insert(c.name, c);
  }
  return !commands_.isEmpty();
}

const Command *Catalog::command(const QString &name) const {
  const auto it = commands_.constFind(name);
  return it == commands_.constEnd() ? nullptr : &it.value();
}

QStringList Catalog::names() const {
  QStringList n = commands_.keys();
  n.sort();
  return n;
}

} // namespace hub
