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

static gboolean
intercept_link_activation(GtkLabel *label, const gchar *uri, gpointer user_data)
{
    (void) label;
    *(gchar **) user_data = g_strdup(uri);
    return TRUE;
}

static void
test_copy_weather_values(void)
{
    WeatherApplet *applet = g_new0(WeatherApplet, 1);
    GtkClipboard *clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    GtkWidget *dialog;
    GtkWidget **checks;
    gchar *text;
    guint i;

    load_settings(applet);
    g_free(applet->language);
    applet->language = g_strdup("de");
    applet->weather = g_new0(WeatherData, 1);
    applet->weather->temperature = 4;
    applet->weather->weather_code = 45;
    applet->weather->wind_speed = 10;
    applet->weather->wind_direction = 225;
    applet->weather->humidity = 98;
    applet->weather->moon_phase = 135;

    gtk_clipboard_set_text(clipboard, "unverändert", -1);
    dialog = make_copy_values_dialog(applet);
    checks = g_object_get_data(G_OBJECT(dialog), "weather-checks");
    for (i = 0; i < 5; i++)
        g_assert_true(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(checks[i])));
    gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_CANCEL);
    text = gtk_clipboard_wait_for_text(clipboard);
    g_assert_cmpstr(text, ==, "unverändert");
    g_free(text);

    dialog = make_copy_values_dialog(applet);
    checks = g_object_get_data(G_OBJECT(dialog), "weather-checks");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(checks[1]), FALSE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(checks[3]), FALSE);
    gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    text = gtk_clipboard_wait_for_text(clipboard);
    g_assert_cmpstr(text, ==, "🌡️ Temp: +4°C\n💨 Wind: ↙10 km/h\n🌙 Mond: 🌔");
    g_free(text);

    applet->fahrenheit = TRUE;
    applet->weather->moon_phase = NAN;
    dialog = make_copy_values_dialog(applet);
    checks = g_object_get_data(G_OBJECT(dialog), "weather-checks");
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(checks[0])), ==, "🌡️ Temp: +39°F");
    g_assert_cmpstr(gtk_button_get_label(GTK_BUTTON(checks[4])), ==, "🌙 Mond: —");
    for (i = 0; i < 5; i++)
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(checks[i]), FALSE);
    gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    text = gtk_clipboard_wait_for_text(clipboard);
    g_assert_cmpstr(text, ==, "");
    g_free(text);
    applet_free(applet);
}

static void
test_context_update_feedback(void)
{
    WeatherApplet *applet = g_new0(WeatherApplet, 1);
    GList *windows;
    GList *item;
    GtkWidget *message = NULL;
    gchar *text = NULL;

    load_settings(applet);
    g_free(applet->language);
    applet->language = g_strdup("de");
    make_test_popup(applet);
    set_update_result(applet, APP_VERSION, NULL, TRUE, TRUE);
    windows = gtk_window_list_toplevels();
    for (item = windows; item; item = item->next)
        if (GTK_IS_MESSAGE_DIALOG(item->data))
            message = GTK_WIDGET(item->data);
    g_assert_nonnull(message);
    g_object_get(message, "text", &text, NULL);
    g_assert_cmpstr(text, ==, "Du verwendest die aktuelle Version.");
    g_free(text);
    gtk_widget_destroy(message);
    g_list_free(windows);
    destroy_test_applet(applet);
}

static void
test_popup_open(void)
{
    WeatherApplet *applet = g_new0(WeatherApplet, 1);
    GtkWidget *window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    GtkWidget *menu;
    GdkEvent *trigger;
    gchar *activated_uri = NULL;

    load_settings(applet);
    menu = make_test_popup(applet);
    g_assert_true(gtk_menu_button_get_popup(GTK_MENU_BUTTON(applet->button)) ==
                  GTK_MENU(menu));
    {
        GtkWidget *header = gtk_widget_get_parent(applet->place_name);
        GList *children = gtk_container_get_children(GTK_CONTAINER(header));
        g_assert_true(g_list_nth_data(children, 0) == applet->prev_button);
        g_assert_true(g_list_nth_data(children, 1) == applet->place_name);
        g_assert_true(g_list_nth_data(children, 2) == applet->next_button);
        g_list_free(children);
    }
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
    {
        GtkWidget *label = applet->version_label;
        const gchar *text = gtk_label_get_text(GTK_LABEL(label));
        const gchar *link = strstr(text, "Mastertac");
        PangoRectangle position;
        GdkEventButton event = { 0 };
        gint x, y, offset_x, offset_y;

        g_assert_nonnull(link);
        g_signal_connect(label, "activate-link",
                         G_CALLBACK(intercept_link_activation), &activated_uri);
        gdk_window_get_origin(gtk_widget_get_window(label), &x, &y);
        gtk_label_get_layout_offsets(GTK_LABEL(label), &offset_x, &offset_y);
        pango_layout_index_to_pos(gtk_label_get_layout(GTK_LABEL(label)), 0,
                                  &position);
        event.x_root = x + offset_x + (position.x + position.width / 2) / PANGO_SCALE;
        event.y_root = y + offset_y + (position.y + position.height / 2) / PANGO_SCALE;
        g_assert_false(pointer_over_version_link(label, &event));
        pango_layout_index_to_pos(gtk_label_get_layout(GTK_LABEL(label)),
                                  (gint) (link - text), &position);
        event.button = 1;
        event.x_root = x + offset_x + (position.x + position.width / 2) / PANGO_SCALE;
        event.y_root = y + offset_y + (position.y + position.height / 2) / PANGO_SCALE;
        event.type = GDK_BUTTON_PRESS;
        g_assert_true(menu_button_event(menu, &event, applet));
        g_assert_null(activated_uri);
        event.type = GDK_BUTTON_RELEASE;
        g_assert_true(menu_button_event(menu, &event, applet));
        g_assert_cmpstr(activated_uri, ==, ORIGINAL_RELEASES_URL);
        g_free(activated_uri);
    }
    gtk_widget_destroy(window);
    g_object_unref(applet->button);
    applet_free(applet);
}

static void
test_latest_release_tag(void)
{
    const gchar *responses[] = {
        "{\"tag_name\":\"v0.5\",\"name\":\"TuX-Wetter 0.5\"}",
        "{\"tag_name\":\"1.2.3\"}",
        "{\"tag_name\":\"v0.6-beta\"}",
        "{\"tag_name\":null}",
        "{\"tag_name\":123}",
        "[]",
        "invalid"
    };
    const gchar *expected[] = { "v0.5", "1.2.3", NULL, NULL, NULL, NULL, NULL };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(responses); i++)
    {
        GBytes *bytes = g_bytes_new_static(responses[i], strlen(responses[i]));
        GError *error = NULL;
        gchar *tag = latest_release_tag(bytes, &error);

        g_assert_cmpstr(tag, ==, expected[i]);
        if (expected[i])
            g_assert_no_error(error);
        else
            g_assert_nonnull(error);
        g_clear_error(&error);
        g_free(tag);
        g_bytes_unref(bytes);
    }
    g_assert_cmpint(compare_versions("v0.7.2", APP_VERSION), >, 0);
    g_assert_cmpint(compare_versions("v0.7.1", APP_VERSION), ==, 0);
    g_assert_cmpint(compare_versions("v0.7.1", "0.6"), >, 0);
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
    applet->weather->n_days = 10;
    applet->forecast_days = 10;
    applet->selected_day = -1;
    for (i = 0; i < 6; i++)
    {
        WeatherHour hour = { .time = "2026-11-28T12:00", .temperature = 10 };
        append_hour(applet, &hour);
    }
    for (i = 0; i < 10; i++)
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
    g_assert_cmpuint(g_list_length(rows), ==, 10);
    select_day(GTK_WIDGET(rows->data), NULL, applet);
    g_assert_cmpint(applet->selected_day, ==, 0);
    g_list_free(rows);
    gtk_widget_get_preferred_height_for_width(
        gtk_widget_get_parent(applet->days_box), 476, &minimum, &natural);
    g_assert_cmpint(natural, >, 0);
    g_test_message("Popup content height with ten days: minimum %d, natural %d px",
                   minimum, natural);
    destroy_test_applet(applet);
}

static void
test_hourly_forecast_visible(void)
{
    WeatherApplet *applet = g_new0(WeatherApplet, 1);
    GtkWidget *menu;
    GList *columns;
    GList *column;
    guint i;

    load_settings(applet);
    menu = make_test_popup(applet);
    gtk_widget_show_all(menu);
    applet->weather = g_new0(WeatherData, 1);
    applet->weather->n_hours = 6;
    applet->weather->n_days = 1;
    applet->weather->days[0].date = g_strdup("2026-11-28");
    for (i = 0; i < applet->weather->n_hours; i++)
    {
        applet->weather->hours[i].time = g_strdup_printf(
            "2026-11-28T%02u:00", 12 + i);
        applet->weather->hours[i].temperature = 10 + i;
    }

    for (i = 0; i < 2; i++)
    {
        applet->selected_day = -1;
        show_hourly_detail(applet);
        columns = gtk_container_get_children(GTK_CONTAINER(applet->hours_box));
        g_assert_cmpuint(g_list_length(columns), ==, 6);
        for (column = columns; column; column = column->next)
        {
            GList *parts = gtk_container_get_children(GTK_CONTAINER(column->data));
            GList *part;
            g_assert_true(gtk_widget_get_visible(GTK_WIDGET(column->data)));
            g_assert_cmpuint(g_list_length(parts), ==, 3);
            for (part = parts; part; part = part->next)
                g_assert_true(gtk_widget_get_visible(GTK_WIDGET(part->data)));
            g_list_free(parts);
        }
        g_list_free(columns);
        applet->selected_day = 0;
        show_hourly_detail(applet);
    }
    destroy_test_applet(applet);
}

static void
test_forecast_day_count(void)
{
    WeatherApplet *applet = g_new0(WeatherApplet, 1);
    guint i, count;

    load_settings(applet);
    make_test_popup(applet);
    applet->weather = g_new0(WeatherData, 1);
    applet->weather->n_days = 10;
    for (i = 0; i < 10; i++)
    {
        applet->weather->days[i].date = g_strdup_printf("2026-12-%02u", i + 1);
        applet->weather->days[i].minimum = (gdouble) i - 5;
        applet->weather->days[i].maximum = (gdouble) i + 2;
    }
    for (count = 5; count <= 10; count++)
    {
        GList *rows;
        applet->forecast_days = count;
        show_day_forecast(applet);
        rows = gtk_container_get_children(GTK_CONTAINER(applet->days_box));
        g_assert_cmpuint(g_list_length(rows), ==, count);
        {
            GtkWidget *row = gtk_bin_get_child(GTK_BIN(rows->data));
            GList *children = gtk_container_get_children(GTK_CONTAINER(row));
            GtkWidget *bar = GTK_WIDGET(g_list_nth_data(children, 5));
            const gdouble *range = g_object_get_data(G_OBJECT(bar), "temperature-range");
            g_assert_cmpfloat(range[0], ==, -5);
            g_assert_cmpfloat(range[1], ==, 2);
            g_assert_cmpfloat(range[2], ==, -5);
            g_assert_cmpfloat(range[3], ==, (gdouble) count + 1);
            g_list_free(children);
        }
        g_list_free(rows);
    }
    applet->selected_day = 9;
    applet->forecast_days = 5;
    show_day_forecast(applet);
    g_assert_cmpint(applet->selected_day, ==, -1);
    applet->forecast_days = 10;
    save_settings(applet);
    destroy_test_applet(applet);
    applet = g_new0(WeatherApplet, 1);
    load_settings(applet);
    g_assert_cmpuint(applet->forecast_days, ==, 10);
    applet->forecast_days = 7;
    save_settings(applet);
    applet_free(applet);
}

static void
test_forecast_columns_aligned(void)
{
    WeatherApplet *applet = g_new0(WeatherApplet, 1);
    GtkWidget *window = gtk_offscreen_window_new();
    GtkWidget *box;
    GtkWidget *parent;
    GList *rows;
    GList *row;
    gint expected_bar_x = -1;
    gint expected_bar_width = -1;
    gint expected_temperature_x = -1;
    gint expected_probability_x = -1;
    gint expected_amount_x = -1;
    guint i;
    const gchar *probabilities[] = { "5%", "100%", "" };
    const gchar *amounts[] = { "", "14 mm", "12 cm Schnee" };
    const WeatherDay days[] = {
        { .date = "2026-11-28", .minimum = -12, .maximum = -2,
          .precipitation_probability = 5 },
        { .date = "2026-11-29", .minimum = 2, .maximum = 10,
          .precipitation_probability = 100, .precipitation_mm = 14 },
        { .date = "2026-11-30", .minimum = -1, .maximum = 21,
          .precipitation_probability = -1, .snowfall_cm = 12 }
    };

    load_settings(applet);
    make_test_popup(applet);
    box = applet->days_box;
    parent = gtk_widget_get_parent(box);
    g_object_ref(box);
    gtk_container_remove(GTK_CONTAINER(parent), box);
    gtk_container_add(GTK_CONTAINER(window), box);
    g_object_unref(box);
    gtk_window_set_default_size(GTK_WINDOW(window), 500, -1);
    for (i = 0; i < G_N_ELEMENTS(days); i++)
        append_day(applet, &days[i], i);
    gtk_widget_show_all(window);
    while (gtk_events_pending())
        gtk_main_iteration();
    rows = gtk_container_get_children(GTK_CONTAINER(box));
    i = 0;
    for (row = rows; row; row = row->next)
    {
        GtkWidget *row_box = gtk_bin_get_child(GTK_BIN(row->data));
        GList *children = gtk_container_get_children(GTK_CONTAINER(row_box));
        GtkWidget *probability = GTK_WIDGET(g_list_nth_data(children, 2));
        GtkWidget *amount = GTK_WIDGET(g_list_nth_data(children, 3));
        GtkWidget *bar = GTK_WIDGET(g_list_nth_data(children, 5));
        GtkWidget *temperature = GTK_WIDGET(g_list_nth_data(children, 6));
        gint x, y, temp_x, temp_y, probability_x, amount_x;

        g_assert_cmpuint(g_list_length(children), ==, 7);
        g_assert_true(gtk_widget_translate_coordinates(bar, box, 0, 0, &x, &y));
        g_assert_true(gtk_widget_translate_coordinates(temperature, box, 0, 0,
                                                        &temp_x, &temp_y));
        g_assert_true(gtk_widget_translate_coordinates(probability, box, 0, 0,
                                                        &probability_x, &temp_y));
        g_assert_true(gtk_widget_translate_coordinates(amount, box, 0, 0,
                                                        &amount_x, &temp_y));
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(probability)), ==,
                        probabilities[i]);
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(amount)), ==, amounts[i]);
        g_assert_cmpint(probability_x, <, x);
        g_assert_cmpint(amount_x - (probability_x +
                        gtk_widget_get_allocated_width(probability)), >=, 9);
        if (expected_bar_x < 0)
        {
            expected_bar_x = x;
            expected_bar_width = gtk_widget_get_allocated_width(bar);
            expected_temperature_x = temp_x;
            expected_probability_x = probability_x;
            expected_amount_x = amount_x;
        }
        g_assert_cmpint(x, ==, expected_bar_x);
        g_assert_cmpint(gtk_widget_get_allocated_width(bar), ==,
                        expected_bar_width);
        g_assert_cmpint(temp_x, ==, expected_temperature_x);
        g_assert_cmpint(probability_x, ==, expected_probability_x);
        g_assert_cmpint(amount_x, ==, expected_amount_x);
        g_list_free(children);
        i++;
    }
    g_list_free(rows);
    gtk_widget_destroy(window);
    destroy_test_applet(applet);
}

static void
test_hourly_columns_aligned(void)
{
    WeatherApplet *applet = g_new0(WeatherApplet, 1);
    GtkWidget *window = gtk_offscreen_window_new();
    GtkWidget *box;
    GtkWidget *parent;
    GList *columns;
    GList *column;
    guint i;
    gint previous_center = -1;

    load_settings(applet);
    make_test_popup(applet);
    applet->weather = g_new0(WeatherData, 1);
    applet->weather->n_hours = 6;
    applet->selected_day = -1;
    for (i = 0; i < applet->weather->n_hours; i++)
    {
        applet->weather->hours[i].time = g_strdup_printf(
            "2026-11-28T%02u:00", 12 + i);
        applet->weather->hours[i].temperature = i == 0 ? -12.0 : (gdouble) i;
    }
    box = applet->hours_box;
    parent = gtk_widget_get_parent(box);
    g_object_ref(box);
    gtk_container_remove(GTK_CONTAINER(parent), box);
    gtk_container_add(GTK_CONTAINER(window), box);
    g_object_unref(box);
    gtk_window_set_default_size(GTK_WINDOW(window), 500, -1);
    show_hourly_detail(applet);
    gtk_widget_show_all(window);
    while (gtk_events_pending())
        gtk_main_iteration();
    columns = gtk_container_get_children(GTK_CONTAINER(box));
    g_assert_cmpuint(g_list_length(columns), ==, 6);
    for (column = columns; column; column = column->next)
    {
        GList *parts = gtk_container_get_children(GTK_CONTAINER(column->data));
        GList *part;
        gint center = -1;
        g_assert_cmpuint(g_list_length(parts), ==, 3);
        for (part = parts; part; part = part->next)
        {
            GtkWidget *widget = GTK_WIDGET(part->data);
            gint x, y;
            g_assert_true(gtk_widget_translate_coordinates(widget, box, 0, 0,
                                                            &x, &y));
            x += gtk_widget_get_allocated_width(widget) / 2;
            if (center < 0)
                center = x;
            g_assert_cmpint(ABS(x - center), <=, 1);
        }
        g_assert_cmpint(center, >, previous_center);
        previous_center = center;
        g_list_free(parts);
    }
    g_list_free(columns);
    gtk_widget_destroy(window);
    destroy_test_applet(applet);
}

static void
test_day_hourly_details(void)
{
    WeatherApplet *applet = g_new0(WeatherApplet, 1);
    const gchar *temperatures[][3] = {
        { "-8°C", "9°C", "—" },
        { "18°F", "48°F", "—" }
    };
    const gchar *icons[] = { "weather-clear", "weather-showers", "weather-snow" };
    const gdouble values[] = { -8, 9, NAN };
    const gint codes[] = { 0, 61, 71 };
    GList *columns;
    guint i, mode;

    load_settings(applet);
    make_test_popup(applet);
    applet->weather = g_new0(WeatherData, 1);
    applet->weather->n_days = 2;
    applet->weather->days[0].date = g_strdup("2026-11-28");
    applet->weather->days[1].date = g_strdup("2026-11-29");
    applet->weather->days[0].n_chart = G_N_ELEMENTS(values);
    for (i = 0; i < G_N_ELEMENTS(values); i++)
    {
        WeatherHour *hour = &applet->weather->days[0].chart[i];
        hour->time = g_strdup_printf("2026-11-28T%02u:00", 6 + i * 3);
        hour->temperature = values[i];
        hour->code = codes[i];
    }

    applet->selected_day = 0;
    for (mode = 0; mode < 2; mode++)
    {
        applet->fahrenheit = mode == 1;
        show_hourly_detail(applet);
        columns = gtk_container_get_children(GTK_CONTAINER(applet->hours_box));
        g_assert_cmpuint(g_list_length(columns), ==, G_N_ELEMENTS(values));
        for (i = 0; i < G_N_ELEMENTS(values); i++)
        {
            GtkWidget *column = GTK_WIDGET(g_list_nth_data(columns, i));
            GList *parts = gtk_container_get_children(GTK_CONTAINER(column));
            const gchar *icon_name;
            GtkIconSize size;
            gchar *expected_time = g_strdup_printf("%02u:00", 6 + i * 3);

            g_assert_true(gtk_widget_get_visible(column));
            g_assert_cmpuint(g_list_length(parts), ==, 3);
            g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(parts->data)),
                            ==, expected_time);
            gtk_image_get_icon_name(GTK_IMAGE(parts->next->data), &icon_name, &size);
            g_assert_cmpstr(icon_name, ==, icons[i]);
            g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(parts->next->next->data)),
                            ==, temperatures[mode][i]);
            g_free(expected_time);
            g_list_free(parts);
        }
        g_list_free(columns);
    }

    applet->selected_day = 1;
    show_hourly_detail(applet);
    columns = gtk_container_get_children(GTK_CONTAINER(applet->hours_box));
    g_assert_cmpuint(g_list_length(columns), ==, 1);
    g_assert_true(GTK_IS_LABEL(columns->data));
    g_assert_true(gtk_widget_get_visible(GTK_WIDGET(columns->data)));
    g_list_free(columns);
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
    g_test_add_func("/context/copy-values", test_copy_weather_values);
    g_test_add_func("/context/update-feedback", test_context_update_feedback);
    g_test_add_func("/updates/latest-release-tag", test_latest_release_tag);
    g_test_add_func("/popup/forecast-layout", test_popup_forecast_layout);
    g_test_add_func("/popup/hourly-forecast-visible", test_hourly_forecast_visible);
    g_test_add_func("/popup/forecast-columns-aligned", test_forecast_columns_aligned);
    g_test_add_func("/popup/forecast-day-count", test_forecast_day_count);
    g_test_add_func("/popup/hourly-columns-aligned", test_hourly_columns_aligned);
    g_test_add_func("/popup/day-hourly-details", test_day_hourly_details);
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
