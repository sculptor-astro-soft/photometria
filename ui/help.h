/* help.h — the «Guía de uso» window of the desktop apps of Sculptor Astro Soft (the same file in every app).
 *
 * The guide is written in plain text files, docs/ayuda/<lang>.txt, one per language (es and en at least; fr and pt
 * when there is a translation). tools/make_help.sh turns them into src/help_text.h, so the text travels inside the
 * program and nothing extra has to be installed on GNU/Linux, BSD or Windows.
 *
 * The format of the text files, kept small on purpose:
 *
 *   # Title of the guide          the first line: the window title
 *   ## A section                  a section: a heading, and an entry in the index on the left
 *   A paragraph, which may run    paragraphs are separated by a blank line; lines inside a paragraph are joined
 *   over several lines.
 *   - an item                     a list item
 *   **bold**                      bold, inside any line
 *   `F1`                          a key or a file name, in monospace
 *
 * The language is the one in use (i18n_lang); when the guide is not in that language, English; then Spanish. */
#ifndef HELP_H
#define HELP_H

#include <gtk/gtk.h>

typedef struct {
    const char *lang;   /* "es", "en", "fr", "pt" */
    const char *text;   /* the whole guide in that language */
} HelpDoc;

/* Opens the guide (or brings it to the front if it is already open).  docs ends with { NULL, NULL }. */
void help_show(GtkWindow *parent, const HelpDoc *docs);

#endif
