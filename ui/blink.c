/* Photometria — blink automático, como el de Astrographia: recorre las
 * ventanas a la vista (las minimizadas no entran) en el orden en que se
 * abrieron, a 1×, 2×, 5× o 10× del intervalo base (500 ms por defecto).
 *
 * Mientras dura, todas se apilan en el lugar y con el zoom y encuadre de la
 * ventana activa, así se ve siempre el mismo campo; al parar vuelven a su
 * lugar y a su encuadre.
 * Copyright (C) 2026 Sculptor Astro Soft. GPL v3 o posterior. */
#include "app.h"
#include "../core/load.h"
#include "i18n.h"

static const int SPEEDS[PM_BLINK_NSPEEDS] = { 1, 2, 5, 10 };

typedef struct {
    PmWin *w;
    int x, y, ww, hh, maximized, user_zoom;
    PmView view;
} Saved;

static struct {
    guint id;
    GArray *saved;   /* Saved: ventanas que participan */
    int cur;
    GtkWidget *combo;
    int updating;
} B;

int pm_blink_speed_factor(void)
{
    return SPEEDS[CLAMP(A.blink_speed, 0, PM_BLINK_NSPEEDS - 1)];
}

static int interval_ms(void)
{
    int ms = A.blink_ms / pm_blink_speed_factor();
    return ms < 20 ? 20 : ms;
}

int pm_blink_running(void) { return B.id != 0; }

/* Saca las ventanas que se cerraron mientras tanto. */
static void prune(void)
{
    for (guint i = 0; B.saved && i < B.saved->len;) {
        Saved *s = &g_array_index(B.saved, Saved, i);
        if (!g_list_find(A.wins, s->w)) g_array_remove_index(B.saved, i);
        else i++;
    }
}

static gboolean tick(gpointer d)
{
    prune();
    if (!B.saved || B.saved->len < 2) {
        pm_blink_stop();
        return FALSE;
    }
    B.cur = (B.cur + 1) % (int)B.saved->len;
    pm_win_activate(g_array_index(B.saved, Saved, B.cur).w);
    return TRUE;
}

static void sync_action(gboolean on)
{
    GtkToggleAction *t = GTK_TOGGLE_ACTION(gtk_action_group_get_action(A.actions, "Blink"));
    if (t && gtk_toggle_action_get_active(t) != on) {
        B.updating = 1;
        gtk_toggle_action_set_active(t, on);
        B.updating = 0;
    }
}

void pm_blink_stop(void)
{
    if (B.id) { g_source_remove(B.id); B.id = 0; }
    if (B.saved) {
        prune();
        for (guint i = 0; i < B.saved->len; i++) {
            Saved *s = &g_array_index(B.saved, Saved, i);
            PmWin *w = s->w;
            w->x = s->x; w->y = s->y; w->w = s->ww; w->h = s->hh;
            w->maximized = s->maximized;
            w->view = s->view;
            w->user_zoom = s->user_zoom;
            pm_win_apply_geometry(w);
            pm_win_set_title(w);
            pm_view_redraw(w);
        }
        g_array_free(B.saved, TRUE);
        B.saved = NULL;
        pm_status(1, _("Blink detenido."));
    }
    sync_action(FALSE);
}

void pm_blink_start(void)
{
    pm_blink_stop();
    /* Participantes: las ventanas a la vista, en el orden en que se abrieron. */
    GArray *a = g_array_new(FALSE, FALSE, sizeof(Saved));
    for (GList *l = A.docs; l; l = l->next)
        for (GList *m = A.wins; m; m = m->next) {
            PmWin *w = m->data;
            if (w->doc != l->data || w->shaded) continue;
            Saved s = { w, w->x, w->y, w->w, w->h, w->maximized, w->user_zoom, w->view };
            g_array_append_val(a, s);
        }
    if (a->len < 2) {
        g_array_free(a, TRUE);
        sync_action(FALSE);
        pm_status(1, _("Para el blink hacen falta al menos dos imágenes a la vista (las minimizadas no entran)."));
        return;
    }
    /* El escenario: la ventana activa (o la primera). */
    PmWin *stage = A.active && !A.active->shaded ? A.active : g_array_index(a, Saved, 0).w;
    B.cur = 0;
    for (guint i = 0; i < a->len; i++) {
        PmWin *w = g_array_index(a, Saved, i).w;
        if (w == stage) B.cur = (int)i;
        if (w == stage) continue;
        w->x = stage->x; w->y = stage->y; w->w = stage->w; w->h = stage->h;
        w->view.zoom = stage->view.zoom;
        w->view.x0 = stage->view.x0;
        w->view.y0 = stage->view.y0;
        w->user_zoom = 1;
        pm_win_apply_geometry(w);
        pm_win_set_title(w);
        pm_view_redraw(w);
    }
    B.saved = a;
    pm_win_activate(stage);
    B.id = g_timeout_add((guint)interval_ms(), tick, NULL);
    sync_action(TRUE);
    pm_log("blink", "n=%u velocidad=%dx intervalo_ms=%d", a->len, pm_blink_speed_factor(), interval_ms());
    pm_status(1, _("Blink %d×: %u imágenes, una cada %.2f s (B o Esc para parar)"),
              pm_blink_speed_factor(), a->len, interval_ms() / 1000.0);
}

void pm_blink_toggle(void)
{
    if (B.id) pm_blink_stop(); else pm_blink_start();
}

void pm_blink_action(GtkToggleAction *t)
{
    if (B.updating) return;
    if (gtk_toggle_action_get_active(t)) { if (!B.id) pm_blink_start(); }
    else if (B.id) pm_blink_stop();
}

/* Cambió la velocidad (menú, barra o teclado): un blink en marcha la sigue enseguida. */
void pm_blink_set_speed(int i)
{
    if (i < 0 || i >= PM_BLINK_NSPEEDS) return;
    A.blink_speed = i;
    if (!B.updating) {
        B.updating = 1;
        if (B.combo && gtk_combo_box_get_active(GTK_COMBO_BOX(B.combo)) != i)
            gtk_combo_box_set_active(GTK_COMBO_BOX(B.combo), i);
        char nm[16];
        g_snprintf(nm, sizeof nm, "Speed%d", SPEEDS[i]);
        GtkAction *ra = gtk_action_group_get_action(A.actions, nm);
        if (ra && !gtk_toggle_action_get_active(GTK_TOGGLE_ACTION(ra))) gtk_toggle_action_set_active(GTK_TOGGLE_ACTION(ra), TRUE);
        B.updating = 0;
    }
    if (B.id) {
        g_source_remove(B.id);
        B.id = g_timeout_add((guint)interval_ms(), tick, NULL);
    }
    pm_status(1, _("Velocidad del blink: %d× (una imagen cada %.2f s)"), SPEEDS[i], interval_ms() / 1000.0);
}

static void on_combo(GtkComboBox *c, gpointer d)
{
    if (!B.updating) pm_blink_set_speed(gtk_combo_box_get_active(c));
}

/* El selector de velocidad para la barra, con su rótulo debajo, como en Astrographia. */
GtkToolItem *pm_blink_speed_item(void)
{
    B.combo = gtk_combo_box_new_text();
    for (int i = 0; i < PM_BLINK_NSPEEDS; i++) {
        char t[8];
        g_snprintf(t, sizeof t, "%d×", SPEEDS[i]);
        gtk_combo_box_append_text(GTK_COMBO_BOX(B.combo), t);
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(B.combo), CLAMP(A.blink_speed, 0, PM_BLINK_NSPEEDS - 1));
    gtk_widget_set_tooltip_text(B.combo, _("Velocidad del blink (1× = el intervalo de Ventana → Intervalo del blink)"));
    GTK_WIDGET_UNSET_FLAGS(B.combo, GTK_CAN_FOCUS);
    g_signal_connect(B.combo, "changed", G_CALLBACK(on_combo), NULL);
    GtkWidget *vb = gtk_vbox_new(FALSE, 0), *al = gtk_alignment_new(0.5, 0.5, 0, 0), *lab = gtk_label_new(_("Velocidad"));
    PangoFontDescription *f = pango_font_description_from_string("Sans 7");
    gtk_widget_modify_font(lab, f);
    pango_font_description_free(f);
    gtk_container_add(GTK_CONTAINER(al), B.combo);
    gtk_box_pack_start(GTK_BOX(vb), al, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vb), lab, FALSE, FALSE, 0);
    GtkToolItem *ti = gtk_tool_item_new();
    gtk_container_add(GTK_CONTAINER(ti), vb);
    return ti;
}

void pm_blink_interval_dialog(void)
{
    GtkWidget *d = gtk_dialog_new_with_buttons(_("Intervalo del blink"), GTK_WINDOW(A.window), GTK_DIALOG_MODAL,
                                               GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OK, GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    GtkWidget *hb = gtk_hbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(hb), 10);
    GtkWidget *sp = gtk_spin_button_new_with_range(50, 10000, 50);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(sp), A.blink_ms);
    gtk_entry_set_activates_default(GTK_ENTRY(sp), TRUE);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new(_("Una imagen cada")), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), sp, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), gtk_label_new(_("ms a 1× (2×, 5× y 10× lo dividen)")), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), hb, FALSE, FALSE, 0);
    gtk_widget_show_all(d);
    gtk_widget_grab_focus(sp);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) {
        gtk_spin_button_update(GTK_SPIN_BUTTON(sp));
        A.blink_ms = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(sp));
        pm_config_save();
        pm_blink_set_speed(A.blink_speed);
    }
    gtk_widget_destroy(d);
}
