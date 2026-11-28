#include "../src/plugin.c"

static gboolean
contains_scrolled_window(GtkWidget *widget)
{
    GList *children;
    GList *child;
    gboolean found = FALSE;

    if (GTK_IS_SCROLLED_WINDOW(widget))
        return TRUE;
    if (!GTK_IS_CONTAINER(widget))
        return FALSE;
    children = gtk_container_get_children(GTK_CONTAINER(widget));
    for (child = children; child && !found; child = child->next)
        found = contains_scrolled_window(GTK_WIDGET(child->data));
    g_list_free(children);
    return found;
}

static GtkWidget *
make_test_popup(WeatherApplet *applet)
{
    applet->button = gtk_menu_button_new();
    g_object_ref_sink(applet->button);
    GtkWidget *menu = build_popover(applet);
    gtk_menu_button_set_popup(GTK_MENU_BUTTON(applet->button), menu);
    return menu;
}

static void
destroy_test_applet(WeatherApplet *applet)
{
    gtk_widget_destroy(applet->button);
    g_object_unref(applet->button);
    applet_free(applet);
}

static void
test_provider_settings(void)
{
    const gchar *ids[] = { "openmeteo", "metno", "dwd" };
    const gchar *old_labels[] = {
        "Open-Meteo", "MET Norway (yr.no)", "DWD über Bright Sky"
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(ids); i++)
    {
        WeatherApplet *applet = g_new0(WeatherApplet, 1);
        GtkWidget *combo;

        load_settings(applet);
        combo = provider_combo_new(applet->provider);
        g_object_ref_sink(combo);
        g_assert_true(gtk_combo_box_set_active_id(GTK_COMBO_BOX(combo), ids[i]));
        set_provider_from_combo(applet, GTK_COMBO_BOX(combo));
        g_assert_cmpstr(applet->provider, ==, ids[i]);
        save_settings(applet);
        gtk_widget_destroy(combo);
        g_object_unref(combo);
        applet_free(applet);

        applet = g_new0(WeatherApplet, 1);
        load_settings(applet);
        combo = provider_combo_new(applet->provider);
        g_object_ref_sink(combo);
        g_assert_cmpstr(gtk_combo_box_get_active_id(GTK_COMBO_BOX(combo)), ==,
                        ids[i]);
        gtk_widget_destroy(combo);
        g_object_unref(combo);

        g_free(applet->provider);
        applet->provider = g_strdup(old_labels[i]);
        save_settings(applet);
        applet_free(applet);
        applet = g_new0(WeatherApplet, 1);
        load_settings(applet);
        g_assert_cmpstr(applet->provider, ==, ids[i]);
        applet_free(applet);
    }
}

static void
test_popup_version_footer(void)
{
    WeatherApplet *applet = g_new0(WeatherApplet, 1);
    GtkWidget *menu;
    GtkWidget *item;
    GtkWidget *outer;
    GtkWidget *footer;
    GtkWidget *label;
    GList *children;

    load_settings(applet);
    menu = make_test_popup(applet);
    g_assert_true(GTK_IS_MENU(menu));
    g_assert_false(contains_scrolled_window(menu));
    children = gtk_container_get_children(GTK_CONTAINER(menu));
    item = GTK_WIDGET(children->data);
    g_list_free(children);
    outer = gtk_bin_get_child(GTK_BIN(item));
    children = gtk_container_get_children(GTK_CONTAINER(outer));
    footer = GTK_WIDGET(g_list_last(children)->data);
    g_list_free(children);
    children = gtk_container_get_children(GTK_CONTAINER(footer));
    label = GTK_WIDGET(g_list_last(children)->data);
    g_assert_true(GTK_IS_LABEL(label));
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(label)), ==,
                    "TuxWetter " APP_VERSION
                    " for from TuxWetter KDE Widget from Mastertac");
    g_assert_cmpint(gtk_widget_get_halign(label), ==, GTK_ALIGN_START);
    g_assert_cmpint(gtk_widget_get_margin_top(label), ==, 8);
    g_list_free(children);
    destroy_test_applet(applet);
}

static void
test_popup_open(void)
{
    WeatherApplet *applet = g_new0(WeatherApplet, 1);
    GtkWidget *window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    GtkWidget *menu;
    GdkEvent *trigger;

    load_settings(applet);
    menu = make_test_popup(applet);
    g_assert_true(gtk_menu_button_get_popup(GTK_MENU_BUTTON(applet->button)) ==
                  GTK_MENU(menu));
    gtk_window_set_type_hint(GTK_WINDOW(window), GDK_WINDOW_TYPE_HINT_DOCK);
    gtk_window_set_default_size(GTK_WINDOW(window), 80, 40);
    gtk_container_add(GTK_CONTAINER(window), applet->button);
    gtk_widget_show_all(applet->button);
    gtk_widget_show_all(menu);
    gtk_widget_hide(applet->update_link);
    gtk_widget_show(window);
    gtk_window_present(GTK_WINDOW(window));
    while (gtk_events_pending())
        gtk_main_iteration();
    trigger = gdk_event_new(GDK_BUTTON_PRESS);
    trigger->button.window = g_object_ref(gtk_widget_get_window(applet->button));
    trigger->button.button = 1;
    trigger->button.time = GDK_CURRENT_TIME;
    gdk_event_set_device(trigger, gdk_seat_get_pointer(
        gdk_display_get_default_seat(gtk_widget_get_display(window))));
    gtk_menu_popup_at_widget(GTK_MENU(menu), applet->button,
                             GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST,
                             trigger);
    gdk_event_free(trigger);
    while (gtk_events_pending())
        gtk_main_iteration();
    g_assert_true(gtk_widget_get_mapped(menu));
    gtk_menu_popdown(GTK_MENU(menu));
    gtk_widget_destroy(window);
    g_object_unref(applet->button);
    applet_free(applet);
}

static void
test_popup_forecast_layout(void)
{
    WeatherApplet *applet = g_new0(WeatherApplet, 1);
    GtkWidget *menu;
    GList *rows;
    guint i;
    gint minimum, natural;

    load_settings(applet);
    menu = make_test_popup(applet);
    g_assert_true(GTK_IS_MENU(menu));
    g_assert_false(contains_scrolled_window(menu));
    applet->weather = g_new0(WeatherData, 1);
    applet->weather->n_days = 7;
    applet->selected_day = -1;
    for (i = 0; i < 6; i++)
    {
        WeatherHour hour = { .time = "2026-11-28T12:00", .temperature = 10 };
        append_hour(applet, &hour);
    }
    for (i = 0; i < 7; i++)
    {
        WeatherDay *day = &applet->weather->days[i];
        day->date = g_strdup("2026-11-28");
        day->minimum = 2;
        day->maximum = 10;
        day->precipitation_probability = 30;
        day->n_chart = 2;
        day->chart[0].time = g_strdup("2026-11-28T08:00");
        day->chart[1].time = g_strdup("2026-11-28T12:00");
        append_day(applet, day, i);
    }
    gtk_label_set_text(GTK_LABEL(applet->details),
        "Wind 15 km/h · gefühlt 6°C · 10°C / 2°C · Feuchte 90%");
    gtk_label_set_text(GTK_LABEL(applet->info),
        "↑ 07:30 · ↓ 16:30 · UV 2 · Regen heute 60% · nächste 2 h 1.0 mm");
    gtk_label_set_text(GTK_LABEL(applet->extras),
        "Luftqualität (EU-Index): 30\n"
        "Pollen (Pollen/m³): Birke 2 · Gräser 3 · Erle 1 · Beifuss 0 · Ambrosia 0 · Olive 0\n"
        "Messstation: Beispielstadt — 8°C (4.0 km)\n"
        "Mond: Zunehmende Sichel (30%) · ↑ 08:00 · ↓ 18:00");
    gtk_widget_show_all(menu);
    gtk_widget_hide(applet->warning);
    gtk_widget_hide(applet->status);
    gtk_widget_hide(applet->update_link);
    g_assert_true(GTK_IS_BOX(gtk_widget_get_parent(applet->hours_box)));
    g_assert_true(GTK_IS_BOX(gtk_widget_get_parent(applet->days_box)));
    rows = gtk_container_get_children(GTK_CONTAINER(applet->days_box));
    g_assert_cmpuint(g_list_length(rows), ==, 7);
    select_day(GTK_WIDGET(rows->data), NULL, applet);
    g_assert_cmpint(applet->selected_day, ==, 0);
    g_list_free(rows);
    gtk_widget_get_preferred_height_for_width(
        gtk_widget_get_parent(applet->days_box), 476, &minimum, &natural);
    g_assert_cmpint(natural, >, 0);
    g_test_message("Popup content height with day chart: minimum %d, natural %d px",
                   minimum, natural);
    destroy_test_applet(applet);
}

int
main(int argc, char **argv)
{
    GError *error = NULL;
    gchar *directory = g_dir_make_tmp("tux-wetter-test-XXXXXX", &error);
    gchar *settings;
    gchar *backup;
    gchar *subdirectory;
    int result;

    if (!directory)
        g_error("Cannot create test directory: %s", error->message);
    g_setenv("XDG_CONFIG_HOME", directory, TRUE);
    g_test_init(&argc, &argv, NULL);
    if (!gtk_init_check(&argc, &argv))
    {
        g_test_message("Skipping provider widget test: no display");
        g_rmdir(directory);
        g_free(directory);
        return 0;
    }
    g_test_add_func("/preferences/provider-persistence", test_provider_settings);
    g_test_add_func("/popup/version-footer", test_popup_version_footer);
    g_test_add_func("/popup/open", test_popup_open);
    g_test_add_func("/popup/forecast-layout", test_popup_forecast_layout);
    result = g_test_run();
    subdirectory = g_build_filename(directory, "tux-wetter-xfce", NULL);
    settings = g_build_filename(subdirectory, "settings.ini", NULL);
    backup = g_strconcat(settings, ".bak", NULL);
    g_remove(backup);
    g_remove(settings);
    g_rmdir(subdirectory);
    g_rmdir(directory);
    g_free(backup);
    g_free(settings);
    g_free(subdirectory);
    g_free(directory);
    return result;
}
