/*--------------------------------------------------------------------
 *    The MB-system:  hub_output.h  26/12/2026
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
/* The terminal output of a run, with a line for input to the program that runs. */
#ifndef HUB_OUTPUT_H_
#define HUB_OUTPUT_H_

#include <QTextCharFormat>
#include <QColor>
#include <QWidget>

class QLineEdit;
class QPlainTextEdit;
class QPushButton;

namespace hub {

/* behind the lines of the running step, here and in the script */
inline const QColor kRunningLine(33, 150, 243, 90);
/* gives these lines the brightness of the pulse, 0 to 1 */
void pulseLines(QPlainTextEdit *text, qreal strength);

class OutputPanel : public QWidget {
  Q_OBJECT
public:
  explicit OutputPanel(QWidget *parent = nullptr);
  void clear();
  void append(const QString &text);                                  // \r goes back to the start of the line
  /* the command of the running step, marked until the next one or clearMark() */
  void appendCommand(const QString &text);
  void clearMark();
  void pulse(qreal strength) { pulseLines(text_, strength); }
  void appendNote(const QString &text, const QColor &color = {});    // a line of the Hub itself
  void setInputEnabled(bool on);
  void focusInput();
  QString text() const;

signals:
  void added(const QString &text); // as it came, with \r
  void inputEntered(const QString &text);

private:
  void insert(const QString &text, const QTextCharFormat &format);
  QPlainTextEdit *text_;
  QLineEdit *input_;
  QPushButton *send_;
  bool replace_line_ = false;
  bool binary_ = false; // the last output was no text
};

} // namespace hub

#endif
