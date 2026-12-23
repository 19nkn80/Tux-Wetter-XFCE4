/*
 * SPDX-FileCopyrightText: 2026 R.Bruns
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "weather.h"

#include <gtk/gtk.h>
#include <json-glib/json-glib.h>
#include <libxfce4panel/libxfce4panel.h>
#include <libsoup/soup.h>
#include <errno.h>
#include <glib/gstdio.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define APP_NAME "TuX-Wetter"
#define APP_VERSION "0.7.1"
#define APP_USER_AGENT "TuX-Wetter-Xfce/" APP_VERSION
#define UPDATE_DEFAULT 15
#define PLACES_KEY "places"
#define RELEASES_PAGE "https://github.com/19nkn80/Tux-Wetter-XFCE4/releases"
#define PROJECT_PAGE "https://github.com/19nkn80/Tux-Wetter-XFCE4"
#define LATEST_RELEASE_URL "https://api.github.com/repos/19nkn80/Tux-Wetter-XFCE4/releases/latest"
#define ORIGINAL_RELEASES_URL "https://github.com/Mastertac2000/tux-wetter/releases"

typedef struct
{
    gchar *name;
    gdouble latitude;
    gdouble longitude;
} Place;

typedef struct
{
    XfcePanelPlugin *plugin;
    GtkWidget *button;
    GtkWidget *panel_box;
    GtkWidget *panel_image;
    GtkWidget *panel_temperature;
    GtkWidget *popover;
    GtkWidget *place_name;
    GtkWidget *current_image;
    GtkWidget *temperature;
    GtkWidget *summary;
    GtkWidget *details;
    GtkWidget *warning;
    GtkWidget *hours_title;
    GtkWidget *hours_box;
    GtkWidget *info;
    GtkWidget *days_box;
    GtkWidget *days_title;
    GtkSizeGroup *day_columns[5];
    GtkWidget *source;
    GtkWidget *status;
    GtkWidget *extras;
    GtkWidget *update_link;
    GtkWidget *version_label;
    GtkWidget *prev_button;
    GtkWidget *next_button;
    GtkWidget *settings_button;
    GtkWidget *update_status;
    gchar *update_version;
    gchar *update_tag;
    gchar *notified_tag;
    GtkWidget *update_dialog;
    gboolean update_check_enabled;
    gint64 last_update_check;
    SoupSession *session;
    GKeyFile *settings;
    gchar *settings_path;
    GPtrArray *places;
    Place *auto_place;
    WeatherData *weather;
    guint place_index;
    gint selected_day;
    guint refresh_minutes;
    guint forecast_days;
    guint request_serial;
    guint refresh_source;
    guint animation_source;
    gchar *provider;
    gchar *language;
    gchar *official_warning;
    gchar *last_notification;
    gboolean fahrenheit;
    gboolean show_panel_icon;
    gboolean show_panel_temperature;
    gboolean show_details;
    gboolean show_forecast;
    gboolean show_air_quality;
    gboolean show_moon;
    gboolean show_measured;
    gboolean animations;
    gboolean auto_location;
    gboolean warnings_enabled;
    gboolean notifications_enabled;
    guint notification_level;
    gchar *theme;
} WeatherApplet;

typedef struct
{
    WeatherApplet *applet;
    GtkWidget *results;
    GtkWidget *status;
    SoupMessage *message;
} SearchContext;

typedef struct
{
    XfcePanelPlugin *plugin;
    SoupMessage *message;
    guint serial;
} WeatherRequest;

typedef struct
{
    XfcePanelPlugin *plugin;
    SoupMessage *message;
    guint serial;
    gboolean metno;
} ProviderRequest;

typedef struct
{
    XfcePanelPlugin *plugin;
    SoupMessage *message;
    guint serial;
    gboolean moon;
} AuxiliaryRequest;

typedef struct
{
    XfcePanelPlugin *plugin;
    SoupMessage *message;
} AutoLocationRequest;

typedef struct
{
    XfcePanelPlugin *plugin;
    SoupMessage *message;
    guint serial;
    gint country;
    gdouble latitude;
    gdouble longitude;
} AlertRequest;

static void fetch_weather(WeatherApplet *applet);
static void update_display(WeatherApplet *applet);
static void show_preferences(WeatherApplet *applet);
static void about_clicked(GtkButton *button, gpointer user_data);
static void save_settings(WeatherApplet *applet);
static gboolean refresh_timeout(gpointer user_data);
static void fetch_provider_current(WeatherApplet *applet);
static void fetch_auxiliary(WeatherApplet *applet);
static void fetch_alerts(WeatherApplet *applet);
static void fetch_auto_location(WeatherApplet *applet);
static void set_animation_state(WeatherApplet *applet);

static void
place_free(gpointer data)
{
    Place *place = data;
    if (!place)
        return;
    g_free(place->name);
    g_free(place);
}

static gboolean
use_english(WeatherApplet *applet)
{
    const gchar *const *languages;

    if (g_strcmp0(applet->language, "en") == 0)
        return TRUE;
    if (g_strcmp0(applet->language, "de") == 0)
        return FALSE;
    languages = g_get_language_names();
    return languages && languages[0] &&
        g_str_has_prefix(languages[0], "en");
}

static Place *
place_new(const gchar *name,
          gdouble latitude,
          gdouble longitude)
{
    Place *place = g_new0(Place, 1);
    place->name = g_strdup(name);
    place->latitude = latitude;
    place->longitude = longitude;
    return place;
}

static Place *
current_place(WeatherApplet *applet)
{
    if (applet->auto_location && applet->auto_place)
        return applet->auto_place;
    if (!applet->places->len)
        return NULL;
    return g_ptr_array_index(applet->places,
                             applet->place_index % applet->places->len);
}

static WeatherApplet *
get_applet(XfcePanelPlugin *plugin)
{
    return g_object_get_data(G_OBJECT(plugin), "tux-weather-applet");
}

static void
load_settings(WeatherApplet *applet)
{
    GError *error = NULL;
    GError *backup_error = NULL;
    gchar **saved_places = NULL;
    gchar *backup_path;
    gsize n_places = 0;
    gsize i;
    gint saved_place_index = 0;
    gboolean loaded;

    applet->settings = g_key_file_new();
    applet->places = g_ptr_array_new_with_free_func(place_free);
    applet->refresh_minutes = UPDATE_DEFAULT;
    applet->forecast_days = 7;
    applet->theme = g_strdup("violett");
    applet->provider = g_strdup("openmeteo");
    applet->language = g_strdup("auto");
    applet->show_panel_icon = TRUE;
    applet->show_panel_temperature = TRUE;
    applet->show_details = TRUE;
    applet->show_forecast = TRUE;
    applet->show_air_quality = TRUE;
    applet->show_moon = TRUE;
    applet->show_measured = TRUE;
    applet->animations = TRUE;
    applet->auto_location = FALSE;
    applet->warnings_enabled = TRUE;
    applet->notifications_enabled = TRUE;
    applet->notification_level = 2;
    applet->update_check_enabled = TRUE;
    applet->settings_path = g_build_filename(g_get_user_config_dir(),
                                             "tux-wetter-xfce",
                                             "settings.ini", NULL);

    loaded = g_key_file_load_from_file(applet->settings, applet->settings_path,
                                       G_KEY_FILE_NONE, &error);
    if (!loaded && !g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT))
        g_warning("%s: cannot read settings: %s", APP_NAME, error->message);
    g_clear_error(&error);

    backup_path = g_strconcat(applet->settings_path, ".bak", NULL);
    if (!loaded)
    {
        loaded = g_key_file_load_from_file(applet->settings, backup_path,
                                           G_KEY_FILE_NONE, &backup_error);
        if (loaded)
            g_warning("%s: restored settings from backup %s",
                      APP_NAME, backup_path);
        else if (!g_error_matches(backup_error, G_FILE_ERROR,
                                  G_FILE_ERROR_NOENT))
            g_warning("%s: cannot read settings backup: %s",
                      APP_NAME, backup_error->message);
    }
    g_clear_error(&backup_error);
    g_free(backup_path);

    if (loaded)
    {
        applet->fahrenheit = g_key_file_get_boolean(applet->settings, "display",
                                                    "fahrenheit", NULL);
        applet->refresh_minutes = (guint) g_key_file_get_integer(applet->settings,
                                                                  "display",
                                                                  "refresh-minutes",
                                                                  NULL);
        g_free(applet->theme);
        applet->theme = g_key_file_get_string(applet->settings, "display",
                                              "theme", NULL);
        g_free(applet->provider);
        applet->provider = g_key_file_get_string(applet->settings, "provider",
                                                  "weather-source", NULL);
        g_free(applet->language);
        applet->language = g_key_file_get_string(applet->settings, "display",
                                                  "language", NULL);
        if (g_key_file_has_key(applet->settings, "display",
                               "show-panel-icon", NULL))
            applet->show_panel_icon = g_key_file_get_boolean(
                applet->settings, "display", "show-panel-icon", NULL);
        if (g_key_file_has_key(applet->settings, "display",
                               "show-panel-temperature", NULL))
            applet->show_panel_temperature = g_key_file_get_boolean(
                applet->settings, "display", "show-panel-temperature", NULL);
        if (g_key_file_has_key(applet->settings, "display",
                               "show-details", NULL))
            applet->show_details = g_key_file_get_boolean(
                applet->settings, "display", "show-details", NULL);
        if (g_key_file_has_key(applet->settings, "display",
                               "show-forecast", NULL))
            applet->show_forecast = g_key_file_get_boolean(
                applet->settings, "display", "show-forecast", NULL);
        if (g_key_file_has_key(applet->settings, "display",
                               "forecast-days", NULL))
        {
            gint days = g_key_file_get_integer(applet->settings, "display",
                                               "forecast-days", NULL);
            if (days >= 5 && days <= 10)
                applet->forecast_days = (guint) days;
            else
                g_warning("%s: invalid forecast-days setting: %d", APP_NAME, days);
        }
        if (g_key_file_has_key(applet->settings, "display",
                               "show-air-quality", NULL))
            applet->show_air_quality = g_key_file_get_boolean(
                applet->settings, "display", "show-air-quality", NULL);
        if (g_key_file_has_key(applet->settings, "display",
                               "show-moon", NULL))
            applet->show_moon = g_key_file_get_boolean(
                applet->settings, "display", "show-moon", NULL);
        if (g_key_file_has_key(applet->settings, "display",
                               "show-measured", NULL))
            applet->show_measured = g_key_file_get_boolean(
                applet->settings, "display", "show-measured", NULL);
        if (g_key_file_has_key(applet->settings, "display",
                               "animations", NULL))
            applet->animations = g_key_file_get_boolean(
                applet->settings, "display", "animations", NULL);
        saved_places = g_key_file_get_string_list(applet->settings, "location",
                                                   PLACES_KEY, &n_places, NULL);
        saved_place_index = g_key_file_get_integer(applet->settings, "location",
                                                  "active-place-index", NULL);
        applet->auto_location = g_key_file_get_boolean(applet->settings,
                                            "location", "auto-enabled", NULL);
        if (g_key_file_has_key(applet->settings, "alerts", "enabled", NULL))
            applet->warnings_enabled = g_key_file_get_boolean(
                applet->settings, "alerts", "enabled", NULL);
        if (g_key_file_has_key(applet->settings, "alerts", "notifications", NULL))
            applet->notifications_enabled = g_key_file_get_boolean(
                applet->settings, "alerts", "notifications", NULL);
        if (g_key_file_has_key(applet->settings, "updates", "enabled", NULL))
            applet->update_check_enabled = g_key_file_get_boolean(
                applet->settings, "updates", "enabled", NULL);
        applet->last_update_check = g_key_file_get_int64(
            applet->settings, "updates", "last-check", NULL);
        if (g_key_file_has_key(applet->settings, "alerts", "minimum-level", NULL))
            applet->notification_level = (guint) g_key_file_get_integer(
                applet->settings, "alerts", "minimum-level", NULL);
        if (g_key_file_has_key(applet->settings, "location", "auto-name", NULL) &&
            g_key_file_has_key(applet->settings, "location", "auto-latitude", NULL) &&
            g_key_file_has_key(applet->settings, "location", "auto-longitude", NULL))
        {
            gchar *name = g_key_file_get_string(applet->settings, "location",
                                                "auto-name", NULL);
            gdouble lat = g_key_file_get_double(applet->settings, "location",
                                                "auto-latitude", NULL);
            gdouble lon = g_key_file_get_double(applet->settings, "location",
                                                "auto-longitude", NULL);
            if (name && isfinite(lat) && isfinite(lon) &&
                lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180)
                applet->auto_place = place_new(name, lat, lon);
            g_free(name);
        }
    }

    if (saved_places)
    {
        for (i = 0; i < n_places; i++)
        {
            gchar **fields = g_strsplit(saved_places[i], "|", 3);
            if (fields[0] && fields[1] && fields[2])
            {
                gchar *name = g_uri_unescape_string(fields[0], NULL);
                gchar *end_lat = NULL;
                gchar *end_lon = NULL;
                gdouble lat = g_ascii_strtod(fields[1], &end_lat);
                gdouble lon = g_ascii_strtod(fields[2], &end_lon);
                if (end_lat != fields[1] && *end_lat == '\0' &&
                    end_lon != fields[2] && *end_lon == '\0' &&
                    isfinite(lat) && isfinite(lon) &&
                    lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180)
                    g_ptr_array_add(applet->places,
                                    place_new(name ? name : fields[0], lat, lon));
                g_free(name);
            }
            g_strfreev(fields);
        }
        g_strfreev(saved_places);
    }

    if (applet->places->len == 0)
        g_ptr_array_add(applet->places, place_new("Luzern", 47.0502, 8.3093));
    if (saved_place_index >= 0 &&
        (guint) saved_place_index < applet->places->len)
        applet->place_index = (guint) saved_place_index;
    if (applet->refresh_minutes < 10 || applet->refresh_minutes > 180)
        applet->refresh_minutes = UPDATE_DEFAULT;
    if (applet->notification_level < 1 || applet->notification_level > 4)
        applet->notification_level = 2;
    if (!applet->theme || !*applet->theme)
    {
        g_free(applet->theme);
        applet->theme = g_strdup("violett");
    }
    if (g_strcmp0(applet->provider, "Open-Meteo") == 0 ||
        g_strcmp0(applet->provider, "MET Norway (yr.no)") == 0 ||
        g_strcmp0(applet->provider, "DWD über Bright Sky") == 0)
    {
        const gchar *id = g_strcmp0(applet->provider, "Open-Meteo") == 0 ?
            "openmeteo" : g_strcmp0(applet->provider, "MET Norway (yr.no)") == 0 ?
            "metno" : "dwd";
        g_free(applet->provider);
        applet->provider = g_strdup(id);
    }
    if (!applet->provider ||
        (g_strcmp0(applet->provider, "openmeteo") != 0 &&
         g_strcmp0(applet->provider, "metno") != 0 &&
         g_strcmp0(applet->provider, "dwd") != 0))
    {
        g_free(applet->provider);
        applet->provider = g_strdup("openmeteo");
    }
    if (!applet->language ||
        (g_strcmp0(applet->language, "auto") != 0 &&
         g_strcmp0(applet->language, "de") != 0 &&
         g_strcmp0(applet->language, "en") != 0))
    {
        g_free(applet->language);
        applet->language = g_strdup("auto");
    }
}

static void
save_settings(WeatherApplet *applet)
{
    gchar **list = g_new0(gchar *, applet->places->len + 1);
    gchar *directory = g_path_get_dirname(applet->settings_path);
    gchar *backup_path = g_strconcat(applet->settings_path, ".bak", NULL);
    GError *error = NULL;
    GError *backup_error = NULL;
    guint i;

    for (i = 0; i < applet->places->len; i++)
    {
        Place *place = g_ptr_array_index(applet->places, i);
        gchar latitude[G_ASCII_DTOSTR_BUF_SIZE];
        gchar longitude[G_ASCII_DTOSTR_BUF_SIZE];
        gchar *name = g_uri_escape_string(place->name, NULL, TRUE);
        g_ascii_dtostr(latitude, sizeof(latitude), place->latitude);
        g_ascii_dtostr(longitude, sizeof(longitude), place->longitude);
        list[i] = g_strdup_printf("%s|%s|%s", name, latitude, longitude);
        g_free(name);
    }
    g_key_file_set_string_list(applet->settings, "location", PLACES_KEY,
                               (const gchar * const *) list, applet->places->len);
    g_key_file_set_integer(applet->settings, "location", "active-place-index",
                           (gint) applet->place_index);
    g_key_file_set_boolean(applet->settings, "location", "auto-enabled",
                           applet->auto_location);
    g_key_file_set_boolean(applet->settings, "alerts", "enabled",
                           applet->warnings_enabled);
    g_key_file_set_boolean(applet->settings, "alerts", "notifications",
                           applet->notifications_enabled);
    g_key_file_set_boolean(applet->settings, "updates", "enabled",
                           applet->update_check_enabled);
    g_key_file_set_int64(applet->settings, "updates", "last-check",
                         applet->last_update_check);
    g_key_file_set_integer(applet->settings, "alerts", "minimum-level",
                           (gint) applet->notification_level);
    if (applet->auto_place)
    {
        g_key_file_set_string(applet->settings, "location", "auto-name",
                              applet->auto_place->name);
        g_key_file_set_double(applet->settings, "location", "auto-latitude",
                              applet->auto_place->latitude);
        g_key_file_set_double(applet->settings, "location", "auto-longitude",
                              applet->auto_place->longitude);
    }
    g_key_file_set_boolean(applet->settings, "display", "fahrenheit",
                           applet->fahrenheit);
    g_key_file_set_integer(applet->settings, "display", "refresh-minutes",
                           (gint) applet->refresh_minutes);
    g_key_file_set_integer(applet->settings, "display", "forecast-days",
                           (gint) applet->forecast_days);
    g_key_file_set_string(applet->settings, "display", "theme", applet->theme);
    g_key_file_set_string(applet->settings, "provider", "weather-source",
                          applet->provider);
    g_key_file_set_string(applet->settings, "display", "language",
                          applet->language);
    g_key_file_set_boolean(applet->settings, "display", "show-panel-icon",
                           applet->show_panel_icon);
    g_key_file_set_boolean(applet->settings, "display",
                           "show-panel-temperature",
                           applet->show_panel_temperature);
    g_key_file_set_boolean(applet->settings, "display", "show-details",
                           applet->show_details);
    g_key_file_set_boolean(applet->settings, "display", "show-forecast",
                           applet->show_forecast);
    g_key_file_set_boolean(applet->settings, "display", "show-air-quality",
                           applet->show_air_quality);
    g_key_file_set_boolean(applet->settings, "display", "show-moon",
                           applet->show_moon);
    g_key_file_set_boolean(applet->settings, "display", "show-measured",
                           applet->show_measured);
    g_key_file_set_boolean(applet->settings, "display", "animations",
                           applet->animations);

    if (g_mkdir_with_parents(directory, 0700) != 0)
    {
        g_warning("%s: cannot create settings directory: %s",
                  APP_NAME, g_strerror(errno));
    }
    else
    {
        if (g_file_test(applet->settings_path, G_FILE_TEST_IS_REGULAR))
        {
            GFile *source_file = g_file_new_for_path(applet->settings_path);
            GFile *backup_file = g_file_new_for_path(backup_path);
            if (!g_file_copy(source_file, backup_file, G_FILE_COPY_OVERWRITE,
                             NULL, NULL, NULL, &backup_error))
                g_warning("%s: cannot back up settings: %s",
                          APP_NAME, backup_error->message);
            else if (g_chmod(backup_path, 0600) != 0)
                g_warning("%s: cannot secure settings backup: %s",
                          APP_NAME, g_strerror(errno));
            g_clear_error(&backup_error);
            g_object_unref(source_file);
            g_object_unref(backup_file);
        }

        if (!g_key_file_save_to_file(applet->settings,
                                     applet->settings_path, &error))
            g_warning("%s: cannot save settings: %s", APP_NAME, error->message);
        else if (g_chmod(applet->settings_path, 0600) != 0)
            g_warning("%s: cannot secure settings file: %s",
                      APP_NAME, g_strerror(errno));
        g_clear_error(&error);
    }

    g_strfreev(list);
    g_free(backup_path);
    g_free(directory);
}

static gchar *
format_temperature(WeatherApplet *applet,
                  gdouble celsius)
{
    gint value = (gint) lround(applet->fahrenheit
                               ? celsius * 9.0 / 5.0 + 32.0
                               : celsius);
    return g_strdup_printf("%d°%s", value, applet->fahrenheit ? "F" : "C");
}

static GtkWidget *
make_label(const gchar *text,
           const gchar *class_name)
{
    GtkWidget *label = gtk_label_new(text);
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    if (class_name)
        gtk_style_context_add_class(gtk_widget_get_style_context(label), class_name);
    return label;
}

static GtkWidget *
make_icon(const gchar *name,
          gint size)
{
    GtkWidget *image = gtk_image_new_from_icon_name(name, GTK_ICON_SIZE_DIALOG);
    gtk_image_set_pixel_size(GTK_IMAGE(image), size);
    return image;
}

static void
clear_box(GtkWidget *box)
{
    GList *children = gtk_container_get_children(GTK_CONTAINER(box));
    GList *item;

    for (item = children; item; item = item->next)
        gtk_widget_destroy(GTK_WIDGET(item->data));
    g_list_free(children);
}

static gchar *
format_short_time(const gchar *iso_time)
{
    if (!iso_time || strlen(iso_time) < 16)
        return g_strdup("--:--");
    return g_strndup(iso_time + 11, 5);
}

static gchar *
format_short_date(const gchar *iso_date)
{
    GDateTime *date;
    gchar *formatted;
    gint year;
    gint month;
    gint day;

    if (!iso_date || strlen(iso_date) < 10)
        return g_strdup("—");
    if (sscanf(iso_date, "%4d-%2d-%2d", &year, &month, &day) != 3)
        return g_strdup(iso_date);
    date = g_date_time_new_local(year, month, day, 12, 0, 0);
    if (!date)
        return g_strdup(iso_date);
    formatted = g_date_time_format(date, "%a");
    g_date_time_unref(date);
    return formatted;
}

static gdouble
json_number(JsonObject *object,
            const gchar *name,
            gdouble fallback)
{
    JsonNode *node;
    GType type;

    if (!object || !json_object_has_member(object, name))
        return fallback;
    node = json_object_get_member(object, name);
    if (!JSON_NODE_HOLDS_VALUE(node))
        return fallback;
    type = json_node_get_value_type(node);
    if (type == G_TYPE_DOUBLE)
        return json_node_get_double(node);
    if (type == G_TYPE_INT64)
        return (gdouble) json_node_get_int(node);
    if (type == G_TYPE_INT)
        return (gdouble) json_node_get_int(node);
    return fallback;
}

static const gchar *
json_string(JsonObject *object,
            const gchar *name)
{
    JsonNode *node;

    if (!object || !json_object_has_member(object, name))
        return NULL;
    node = json_object_get_member(object, name);
    return JSON_NODE_HOLDS_VALUE(node) &&
           json_node_get_value_type(node) == G_TYPE_STRING
        ? json_node_get_string(node) : NULL;
}

static const gchar *
wind_arrow(gdouble degrees)
{
    static const gchar *arrows[] = {
        "↓", "↙", "←", "↖", "↑", "↗", "→", "↘"
    };
    gint index;

    if (!isfinite(degrees))
        return "";
    index = ((gint) lround(fmod(degrees + 180.0 + 360.0, 360.0) / 45.0)) % 8;
    return arrows[index];
}

static void
append_hour(WeatherApplet *applet,
            const WeatherHour *hour)
{
    GtkWidget *column = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    GtkWidget *time_label;
    GtkWidget *temperature_label;
    GtkWidget *icon;
    gchar *time = format_short_time(hour->time);
    gchar *temperature = isfinite(hour->temperature)
        ? format_temperature(applet, hour->temperature) : g_strdup("—");

    gtk_widget_set_hexpand(column, TRUE);
    gtk_widget_set_halign(column, GTK_ALIGN_FILL);
    time_label = make_label(time, "weather-small");
    temperature_label = make_label(temperature, "weather-value");
    icon = make_icon(weather_icon_name(hour->code, !hour->is_night), 32);
    gtk_widget_set_halign(time_label, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(temperature_label, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(icon, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(column), time_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(column), icon, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(column), temperature_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(applet->hours_box), column, TRUE, TRUE, 3);
    gtk_widget_show_all(column);

    g_free(time);
    g_free(temperature);
}

static void
show_hourly_detail(WeatherApplet *applet)
{
    guint i;

    clear_box(applet->hours_box);
    if (applet->selected_day >= 0 &&
        (guint) applet->selected_day < applet->weather->n_days)
    {
        WeatherDay *day = &applet->weather->days[applet->selected_day];
        gchar *date = format_short_date(day->date);
        gchar *title = g_strdup_printf(
            use_english(applet) ? "Day details · %s" : "Tagesverlauf · %s",
            date);
        gtk_label_set_text(GTK_LABEL(applet->hours_title), title);
        if (day->n_chart == 0)
        {
            GtkWidget *message = make_label(
                use_english(applet)
                ? "No hourly data available for this day."
                : "Für diesen Tag liegen keine Stundenwerte vor.",
                "weather-small");
            gtk_box_pack_start(GTK_BOX(applet->hours_box), message, TRUE, TRUE, 0);
            gtk_widget_show(message);
        }
        else
            for (i = 0; i < day->n_chart; i++)
                append_hour(applet, &day->chart[i]);
        g_free(title);
        g_free(date);
    }
    else
    {
        gtk_label_set_text(GTK_LABEL(applet->hours_title),
                           use_english(applet) ? "Next hours" : "Nächste Stunden");
        for (i = 0; i < applet->weather->n_hours; i++)
            append_hour(applet, &applet->weather->hours[i]);
    }
}

static gboolean
select_day(GtkWidget *widget,
           GdkEventButton *event,
           gpointer user_data)
{
    WeatherApplet *applet = user_data;
    gint index = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(widget), "day-index")) - 1;

    (void) event;
    if (index == applet->selected_day)
        applet->selected_day = -1;
    else
        applet->selected_day = index;
    show_hourly_detail(applet);
    return TRUE;
}

static gboolean
draw_temperature_range(GtkWidget *widget, cairo_t *cr, gpointer user_data)
{
    const gdouble *values = user_data;
    gdouble width = gtk_widget_get_allocated_width(widget);
    gdouble y = gtk_widget_get_allocated_height(widget) / 2.0;
    gdouble range = values[3] - values[2];
    cairo_pattern_t *gradient;

    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_width(cr, 6);
    cairo_set_source_rgba(cr, 1, 1, 1, 0.22);
    cairo_move_to(cr, 4, y);
    cairo_line_to(cr, width - 4, y);
    cairo_stroke(cr);
    if (!isfinite(values[0]) || !isfinite(values[1]) || range <= 0 || width <= 8)
        return FALSE;
    gradient = cairo_pattern_create_linear(
        4 + (width - 8) * (values[0] - values[2]) / range, 0,
        4 + (width - 8) * (values[1] - values[2]) / range + 1, 0);
    cairo_pattern_add_color_stop_rgb(gradient, 0, 0.35, 0.75, 0.95);
    cairo_pattern_add_color_stop_rgb(gradient, 1, 1.0, 0.74, 0.38);
    cairo_set_source(cr, gradient);
    cairo_move_to(cr, 4 + (width - 8) * (values[0] - values[2]) / range, y);
    cairo_line_to(cr, 4 + (width - 8) * (values[1] - values[2]) / range, y);
    cairo_stroke(cr);
    cairo_pattern_destroy(gradient);
    return FALSE;
}

static void
append_day(WeatherApplet *applet,
           const WeatherDay *day,
           guint day_index)
{
    GtkWidget *event_box = gtk_event_box_new();
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 9);
    GtkWidget *date_label;
    GtkWidget *min_label;
    GtkWidget *max_label;
    GtkWidget *precipitation_label;
    GtkWidget *amount_label;
    GtkWidget *icon;
    GtkWidget *bar;
    gchar *date = format_short_date(day->date);
    gchar *minimum = isfinite(day->minimum)
        ? format_temperature(applet, day->minimum) : g_strdup("—");
    gchar *maximum = isfinite(day->maximum)
        ? format_temperature(applet, day->maximum) : g_strdup("—");
    gchar *probability;
    gchar *amount = NULL;
    gchar *precipitation;
    gdouble *range = g_new(gdouble, 4);
    guint i;
    if (isfinite(day->snowfall_cm) && day->snowfall_cm >= 1)
        amount = day->precipitation_probability >= 0
            ? g_strdup_printf("%.0f cm", day->snowfall_cm)
            : g_strdup_printf("%.0f cm Schnee", day->snowfall_cm);
    else if (isfinite(day->precipitation_mm) && day->precipitation_mm >= 0.1)
        amount = g_strdup_printf("%.0f mm", day->precipitation_mm);
    probability = day->precipitation_probability >= 0
        ? g_strdup_printf("%d%%", day->precipitation_probability)
        : g_strdup(amount ? "" : "—");
    if (amount && *probability)
        precipitation = g_strdup_printf("%s · %s", probability, amount);
    else
        precipitation = g_strdup(amount ? amount : probability);
    if (!amount)
        amount = g_strdup("");

    gtk_widget_set_hexpand(row, TRUE);
    date_label = make_label(date, "weather-day");
    gtk_widget_set_size_request(date_label, 45, -1);
    min_label = make_label(minimum, "weather-small");
    max_label = make_label(maximum, "weather-value");
    precipitation_label = make_label(probability, "weather-small");
    amount_label = make_label(amount, "weather-small");
    gtk_widget_set_halign(min_label, GTK_ALIGN_FILL);
    gtk_widget_set_halign(max_label, GTK_ALIGN_FILL);
    gtk_widget_set_halign(precipitation_label, GTK_ALIGN_FILL);
    gtk_widget_set_halign(amount_label, GTK_ALIGN_FILL);
    gtk_label_set_xalign(GTK_LABEL(min_label), 1.0);
    gtk_label_set_xalign(GTK_LABEL(max_label), 1.0);
    gtk_label_set_xalign(GTK_LABEL(precipitation_label), 1.0);
    gtk_label_set_xalign(GTK_LABEL(amount_label), 1.0);
    gtk_size_group_add_widget(applet->day_columns[0], date_label);
    gtk_size_group_add_widget(applet->day_columns[1], min_label);
    gtk_size_group_add_widget(applet->day_columns[2], max_label);
    gtk_size_group_add_widget(applet->day_columns[3], precipitation_label);
    gtk_size_group_add_widget(applet->day_columns[4], amount_label);
    icon = make_icon(weather_icon_name(day->code, TRUE), 28);
    range[0] = day->minimum;
    range[1] = day->maximum;
    range[2] = isfinite(day->minimum) ? day->minimum : G_MAXDOUBLE;
    range[3] = isfinite(day->maximum) ? day->maximum : -G_MAXDOUBLE;
    if (applet->weather)
        for (i = 0; i < MIN(applet->weather->n_days, applet->forecast_days); i++)
        {
            const WeatherDay *other = &applet->weather->days[i];
            if (isfinite(other->minimum))
                range[2] = MIN(range[2], other->minimum);
            if (isfinite(other->maximum))
                range[3] = MAX(range[3], other->maximum);
        }
    if (range[3] - range[2] < 0.1)
    {
        range[2] -= 0.5;
        range[3] += 0.5;
    }
    bar = gtk_drawing_area_new();
    g_signal_connect(bar, "draw", G_CALLBACK(draw_temperature_range), range);
    g_object_set_data_full(G_OBJECT(bar), "temperature-range", range, g_free);
    gtk_widget_set_hexpand(bar, TRUE);
    gtk_widget_set_size_request(bar, 84, 9);
    gtk_widget_set_tooltip_text(bar, precipitation);
    gtk_box_pack_start(GTK_BOX(row), date_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), icon, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), precipitation_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), amount_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), min_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), bar, TRUE, TRUE, 3);
    gtk_box_pack_start(GTK_BOX(row), max_label, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(event_box), row);
    g_object_set_data(G_OBJECT(event_box), "day-index",
                      GINT_TO_POINTER((gint) day_index + 1));
    g_signal_connect(event_box, "button-press-event",
                     G_CALLBACK(select_day), applet);
    gtk_widget_set_tooltip_text(event_box,
                                "Anklicken: Temperaturverlauf; erneut anklicken: Stunden");
    gtk_box_pack_start(GTK_BOX(applet->days_box), event_box, FALSE, FALSE, 0);
    gtk_widget_show_all(event_box);

    g_free(date);
    g_free(minimum);
    g_free(maximum);
    g_free(probability);
    g_free(amount);
    g_free(precipitation);
}

static void
show_day_forecast(WeatherApplet *applet)
{
    guint i;
    gchar *title = g_strdup_printf(use_english(applet) ? "%u-day forecast" :
                                   "%u-Tage-Vorschau", applet->forecast_days);

    gtk_label_set_text(GTK_LABEL(applet->days_title), title);
    g_free(title);
    if (applet->selected_day >= (gint) MIN(applet->weather->n_days, applet->forecast_days))
        applet->selected_day = -1;
    show_hourly_detail(applet);
    clear_box(applet->days_box);
    for (i = 0; i < MIN(applet->weather->n_days, applet->forecast_days); i++)
        append_day(applet, &applet->weather->days[i], i);
}

static void
apply_display_options(WeatherApplet *applet)
{
    gtk_widget_set_visible(applet->panel_image, applet->show_panel_icon);
    gtk_widget_set_visible(applet->panel_temperature,
                           applet->show_panel_temperature);
    gtk_widget_set_visible(applet->details, applet->show_details);
    gtk_widget_set_visible(applet->info, applet->show_details);
    gtk_widget_set_visible(applet->extras,
                           applet->show_details &&
                           (applet->show_air_quality || applet->show_moon ||
                            applet->show_measured));
    gtk_widget_set_visible(applet->hours_title, applet->show_forecast);
    gtk_widget_set_visible(applet->hours_box, applet->show_forecast);
    gtk_widget_set_visible(applet->days_title, applet->show_forecast);
    gtk_widget_set_visible(applet->days_box, applet->show_forecast);
}

static gboolean
animate_weather_icon(gpointer user_data)
{
    WeatherApplet *applet = user_data;
    gdouble seconds = g_get_monotonic_time() / 1000000.0;
    gdouble opacity;

    if (!applet->animations || !gtk_widget_get_mapped(applet->popover))
    {
        gtk_widget_set_opacity(applet->current_image, 1.0);
        applet->animation_source = 0;
        return G_SOURCE_REMOVE;
    }
    opacity = 0.92 + 0.08 * (0.5 + 0.5 * sin(seconds * G_PI / 3.0));
    gtk_widget_set_opacity(applet->current_image, opacity);
    return G_SOURCE_CONTINUE;
}

static void
set_animation_state(WeatherApplet *applet)
{
    if (applet->animations && gtk_widget_get_mapped(applet->popover))
    {
        if (!applet->animation_source)
            applet->animation_source = g_timeout_add(100,
                animate_weather_icon, applet);
    }
    else
    {
        if (applet->animation_source)
        {
            g_source_remove(applet->animation_source);
            applet->animation_source = 0;
        }
        gtk_widget_set_opacity(applet->current_image, 1.0);
    }
}

static void
popup_mapped(GtkWidget *widget,
             gpointer user_data)
{
    (void) widget;
    set_animation_state(user_data);
}

static void
popup_unmapped(GtkWidget *widget,
               gpointer user_data)
{
    (void) widget;
    set_animation_state(user_data);
}

static void
update_display(WeatherApplet *applet)
{
    Place *place;
    gchar *temperature;
    gchar *minimum;
    gchar *maximum;
    gchar *wind;
    gchar *humidity;
    gchar *feels;
    gchar *uv;
    gchar *sunrise;
    gchar *sunset;
    gchar *details;
    gchar *info;
    gchar *extras;
    gchar *warning_text = NULL;
    gboolean english;
    gboolean pollen_added = FALSE;

    if (applet->places->len == 0 || !applet->weather)
        return;
    place = current_place(applet);
    if (!place)
        return;
    english = use_english(applet);

    gtk_label_set_text(GTK_LABEL(applet->place_name), place->name);
    gtk_image_set_from_icon_name(GTK_IMAGE(applet->current_image),
                                 weather_icon_name(applet->weather->weather_code,
                                                   applet->weather->is_day),
                                 GTK_ICON_SIZE_DIALOG);
    gtk_image_set_pixel_size(GTK_IMAGE(applet->current_image), 78);

    temperature = format_temperature(applet, applet->weather->temperature);
    minimum = format_temperature(applet, applet->weather->today_minimum);
    maximum = format_temperature(applet, applet->weather->today_maximum);
    feels = isfinite(applet->weather->apparent_temperature)
        ? format_temperature(applet, applet->weather->apparent_temperature)
        : g_strdup("—");
    wind = isfinite(applet->weather->wind_speed)
        ? g_strdup_printf("%s %.0f km/h %s",
                          english ? "Wind" : "Wind",
                          applet->weather->wind_speed,
                          wind_arrow(applet->weather->wind_direction))
        : g_strdup("Wind —");
    humidity = isfinite(applet->weather->humidity)
        ? g_strdup_printf("%s %.0f%%", english ? "Humidity" : "Feuchte",
                          applet->weather->humidity)
        : g_strdup(english ? "Humidity —" : "Feuchte —");
    gtk_label_set_text(GTK_LABEL(applet->temperature), temperature);
    gtk_label_set_text(GTK_LABEL(applet->summary), english
        ? weather_description_english(applet->weather->weather_code,
                                      applet->weather->is_day)
        : weather_description(applet->weather->weather_code,
                              applet->weather->is_day));
    details = english
        ? g_strdup_printf("%s   ·   feels like %s   ·   %s / %s   ·   %s",
                          wind, feels, maximum, minimum, humidity)
        : g_strdup_printf("%s   ·   gefühlt %s   ·   %s / %s   ·   %s",
                          wind, feels, maximum, minimum, humidity);
    gtk_label_set_text(GTK_LABEL(applet->details), details);
    extras = g_strdup("");
    if (applet->show_air_quality && isfinite(applet->weather->european_aqi))
    {
        gchar *next = g_strdup_printf(english
                                      ? "Air quality (EU index): %.0f"
                                      : "Luftqualität (EU-Index): %.0f",
                                      applet->weather->european_aqi);
        g_free(extras);
        extras = next;
    }
    if (applet->show_air_quality)
    {
        const struct
        {
            const gchar *name_de;
            const gchar *name_en;
            gdouble value;
        } pollen[] = {
            { "Birke", "Birch", applet->weather->birch_pollen },
            { "Gräser", "Grass", applet->weather->grass_pollen },
            { "Erle", "Alder", applet->weather->alder_pollen },
            { "Beifuss", "Mugwort", applet->weather->mugwort_pollen },
            { "Ambrosia", "Ragweed", applet->weather->ragweed_pollen },
            { "Olive", "Olive", applet->weather->olive_pollen }
        };
        guint pollen_index;
        for (pollen_index = 0; pollen_index < G_N_ELEMENTS(pollen);
             pollen_index++)
        {
            if (isfinite(pollen[pollen_index].value))
            {
                const gchar *separator;
                if (pollen_added)
                    separator = " · ";
                else if (*extras)
                    separator = english ? "\nPollen (pollen/m³): "
                                        : "\nPollen (Pollen/m³): ";
                else
                    separator = english ? "Pollen (pollen/m³): "
                                        : "Pollen (Pollen/m³): ";
                gchar *next = g_strdup_printf("%s%s%s %.0f",
                    extras, separator,
                    english ? pollen[pollen_index].name_en
                            : pollen[pollen_index].name_de,
                    pollen[pollen_index].value);
                g_free(extras);
                extras = next;
                pollen_added = TRUE;
            }
        }
    }
    if (applet->show_measured &&
        isfinite(applet->weather->measured_temperature))
    {
        gchar *measured = format_temperature(
            applet, applet->weather->measured_temperature);
        gchar *distance = isfinite(applet->weather->measured_distance_km)
            ? g_strdup_printf(" (%.1f km)",
                              applet->weather->measured_distance_km)
            : g_strdup("");
        gchar *next = g_strdup_printf("%s%s%s: %s — %s%s",
            extras, *extras ? "\n" : "",
            english ? "Station" : "Messstation",
            applet->weather->station_name ? applet->weather->station_name : "DWD",
            measured, distance);
        g_free(measured);
        g_free(distance);
        g_free(extras);
        extras = next;
    }
    if (applet->show_moon && isfinite(applet->weather->moon_phase))
    {
        gdouble phase = fmod(applet->weather->moon_phase + 360.0, 360.0);
        gchar *moonrise = format_short_time(applet->weather->moonrise);
        gchar *moonset = format_short_time(applet->weather->moonset);
        const gchar *name = english
            ? phase < 10 || phase >= 350 ? "New moon"
              : phase < 80 ? "Waxing crescent"
              : phase < 100 ? "First quarter"
              : phase < 170 ? "Waxing gibbous"
              : phase < 190 ? "Full moon"
              : phase < 260 ? "Waning gibbous"
              : phase < 280 ? "Last quarter" : "Waning crescent"
            : phase < 10 || phase >= 350 ? "Neumond"
              : phase < 80 ? "Zunehmende Sichel"
              : phase < 100 ? "Erstes Viertel"
              : phase < 170 ? "Zunehmender Mond"
              : phase < 190 ? "Vollmond"
              : phase < 260 ? "Abnehmender Mond"
              : phase < 280 ? "Letztes Viertel" : "Abnehmende Sichel";
        gchar *next = g_strdup_printf(
            "%s%s%s: %s (%d%%) · ↑ %s · ↓ %s",
            extras, *extras ? "\n" : "", english ? "Moon" : "Mond", name,
            (gint) lround((1.0 - cos(phase * G_PI / 180.0)) * 50.0),
            moonrise, moonset);
        g_free(extras);
        extras = next;
        g_free(moonrise);
        g_free(moonset);
    }
    gtk_label_set_text(GTK_LABEL(applet->extras), extras);

    if (applet->official_warning)
        warning_text = g_strdup(applet->official_warning);
    else if (applet->weather->wind_gusts >= 50)
        warning_text = g_strdup_printf(english
            ? "⚠ Gusts up to %.0f km/h" : "⚠ Böen bis %.0f km/h",
            applet->weather->wind_gusts);
    gtk_label_set_text(GTK_LABEL(applet->warning),
                       warning_text ? warning_text : "");
    gtk_widget_set_visible(applet->warning, warning_text != NULL);

    show_day_forecast(applet);

    uv = isfinite(applet->weather->uv_index)
        ? g_strdup_printf("UV %.0f", applet->weather->uv_index)
        : g_strdup("UV —");
    sunrise = format_short_time(applet->weather->sunrise);
    sunset = format_short_time(applet->weather->sunset);
    if (isfinite(applet->weather->precipitation_probability) &&
        isfinite(applet->weather->precipitation_next_2h_mm))
        info = g_strdup_printf(english
            ? "↑ %s   ↓ %s   ·   %s   ·   Rain today %.0f%% · next 2 h %.1f mm"
            : "↑ %s   ↓ %s   ·   %s   ·   Regen heute %.0f%% · nächste 2 h %.1f mm",
            sunrise, sunset, uv, applet->weather->precipitation_probability,
            applet->weather->precipitation_next_2h_mm);
    else if (isfinite(applet->weather->precipitation_probability))
        info = g_strdup_printf(english
            ? "↑ %s   ↓ %s   ·   %s   ·   Rain today %.0f%%"
            : "↑ %s   ↓ %s   ·   %s   ·   Regen heute %.0f%%",
            sunrise, sunset, uv,
            applet->weather->precipitation_probability);
    else
        info = g_strdup_printf("↑ %s   ↓ %s   ·   %s", sunrise, sunset, uv);
    gtk_label_set_text(GTK_LABEL(applet->info), info);
    if (g_strcmp0(applet->provider, "metno") == 0)
        gtk_label_set_markup(GTK_LABEL(applet->source), english
            ? "<a href=\"https://www.met.no/en\">"
              "Current: MET Norway · Forecast: Open-Meteo</a>"
            : "<a href=\"https://www.met.no/en\">"
              "Aktuell: MET Norway · Vorhersage: Open-Meteo</a>");
    else if (g_strcmp0(applet->provider, "dwd") == 0)
        gtk_label_set_markup(GTK_LABEL(applet->source), english
            ? "<a href=\"https://brightsky.dev/\">"
              "Current: DWD / Bright Sky · Forecast: Open-Meteo</a>"
            : "<a href=\"https://brightsky.dev/\">"
              "Aktuell: DWD / Bright Sky · Vorhersage: Open-Meteo</a>");
    else
        gtk_label_set_markup(GTK_LABEL(applet->source), english
            ? "<a href=\"https://open-meteo.com/\">Weather data: Open-Meteo.com</a>"
            : "<a href=\"https://open-meteo.com/\">Wetterdaten: Open-Meteo.com</a>");
    gtk_widget_set_tooltip_text(applet->source,
        "Open-Meteo · MET Norway · DWD/Bright Sky · "
        "Luft/Pollen: Open-Meteo/Copernicus · Warnungen: MeteoAlarm, "
        "GeoSphere, DWD · Ortsuche: GeoNames");

    gtk_image_set_from_icon_name(GTK_IMAGE(applet->panel_image),
                                 weather_icon_name(applet->weather->weather_code,
                                                   applet->weather->is_day),
                                 GTK_ICON_SIZE_MENU);
    gtk_image_set_pixel_size(GTK_IMAGE(applet->panel_image),
                             xfce_panel_plugin_get_icon_size(applet->plugin) + 4);
    gtk_label_set_text(GTK_LABEL(applet->panel_temperature), temperature);
    {
        gchar *tooltip = g_strdup_printf("%s: %s · %s",
                                         place->name, temperature,
                                         weather_description(applet->weather->weather_code,
                                                             applet->weather->is_day));
        gtk_widget_set_tooltip_text(applet->button, tooltip);
        g_free(tooltip);
    }
    apply_display_options(applet);

    g_free(temperature);
    g_free(minimum);
    g_free(maximum);
    g_free(feels);
    g_free(wind);
    g_free(humidity);
    g_free(details);
    g_free(warning_text);
    g_free(uv);
    g_free(sunrise);
    g_free(sunset);
    g_free(info);
    g_free(extras);
}

static void
show_fetch_error(WeatherApplet *applet,
                 const gchar *message)
{
    const gchar *text = message && *message
        ? message : "Wetterabruf fehlgeschlagen";

    gtk_label_set_text(GTK_LABEL(applet->status), text);
    gtk_widget_show(applet->status);
    gtk_label_set_text(GTK_LABEL(applet->panel_temperature), "!");
    gtk_widget_set_tooltip_text(applet->button, text);
    g_warning("%s: %s", APP_NAME, text);
}

static void
provider_request_free(ProviderRequest *request)
{
    g_object_unref(request->message);
    g_object_unref(request->plugin);
    g_free(request);
}

static void
provider_loaded(GObject *source,
                GAsyncResult *result,
                gpointer user_data)
{
    ProviderRequest *request = user_data;
    WeatherApplet *applet = get_applet(request->plugin);
    GError *error = NULL;
    GBytes *bytes = soup_session_send_and_read_finish(SOUP_SESSION(source),
                                                       result, &error);
    gsize length = 0;
    const gchar *body;
    gboolean applied = FALSE;

    if (!applet || request->serial != applet->request_serial ||
        !applet->weather)
    {
        g_clear_error(&error);
        g_clear_pointer(&bytes, g_bytes_unref);
        provider_request_free(request);
        return;
    }
    if (!bytes)
    {
        gtk_label_set_text(GTK_LABEL(applet->status),
                           error ? error->message : "Wetteranbieter nicht erreichbar");
        gtk_widget_show(applet->status);
        g_warning("%s: selected provider request failed: %s", APP_NAME,
                  error ? error->message : "unknown error");
        g_clear_error(&error);
        provider_request_free(request);
        return;
    }
    body = g_bytes_get_data(bytes, &length);
    if (soup_message_get_status(request->message) >= 400)
    {
        gchar *message = g_strdup_printf("Wetteranbieter antwortet mit HTTP %u",
                         soup_message_get_status(request->message));
        gtk_label_set_text(GTK_LABEL(applet->status), message);
        gtk_widget_show(applet->status);
        g_warning("%s: %s", APP_NAME, message);
        g_free(message);
    }
    else if (request->metno)
        applied = weather_data_apply_metno_current(body, length,
                                                   applet->weather, &error);
    else
        applied = weather_data_apply_brightsky_current(body, length,
                                                       applet->weather, &error);
    if (applied)
    {
        gtk_widget_hide(applet->status);
        update_display(applet);
    }
    else if (!error && soup_message_get_status(request->message) < 400)
    {
        error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                                   "Selected provider returned unusable weather data");
        gtk_label_set_text(GTK_LABEL(applet->status), error->message);
        gtk_widget_show(applet->status);
        g_warning("%s: %s", APP_NAME, error->message);
    }
    g_clear_error(&error);
    g_bytes_unref(bytes);
    provider_request_free(request);
}

static void
fetch_provider_current(WeatherApplet *applet)
{
    Place *place;
    gchar *latitude;
    gchar *longitude;
    gchar *url;
    SoupMessage *message;
    ProviderRequest *request;
    gboolean metno = g_strcmp0(applet->provider, "metno") == 0;

    if (g_strcmp0(applet->provider, "openmeteo") == 0 ||
        applet->places->len == 0)
        return;
    place = current_place(applet);
    if (!place)
        return;
    latitude = weather_coordinate_to_query(place->latitude);
    longitude = weather_coordinate_to_query(place->longitude);
    if (metno)
        url = g_strdup_printf("https://api.met.no/weatherapi/locationforecast/2.0/compact?"
                              "lat=%s&lon=%s", latitude, longitude);
    else
        url = g_strdup_printf("https://api.brightsky.dev/current_weather?"
                              "lat=%s&lon=%s&max_dist=50000",
                              latitude, longitude);
    g_free(latitude);
    g_free(longitude);
    message = soup_message_new("GET", url);
    g_free(url);
    if (!message)
    {
        gtk_label_set_text(GTK_LABEL(applet->status),
                           "Wetteranbieter-Abfrage konnte nicht vorbereitet werden");
        gtk_widget_show(applet->status);
        return;
    }
    soup_message_headers_append(soup_message_get_request_headers(message),
                                "User-Agent", metno
                                ? APP_USER_AGENT " (MET Norway)"
                                : APP_USER_AGENT);
    request = g_new0(ProviderRequest, 1);
    request->plugin = g_object_ref(applet->plugin);
    request->message = g_object_ref(message);
    request->serial = applet->request_serial;
    request->metno = metno;
    soup_session_send_and_read_async(applet->session, message,
                                     G_PRIORITY_DEFAULT, NULL,
                                     provider_loaded, request);
    g_object_unref(message);
}

static void
auxiliary_request_free(AuxiliaryRequest *request)
{
    g_object_unref(request->message);
    g_object_unref(request->plugin);
    g_free(request);
}

static void
auxiliary_loaded(GObject *source,
                 GAsyncResult *result,
                 gpointer user_data)
{
    AuxiliaryRequest *request = user_data;
    WeatherApplet *applet = get_applet(request->plugin);
    GError *error = NULL;
    GBytes *bytes = soup_session_send_and_read_finish(SOUP_SESSION(source),
                                                       result, &error);
    gsize length = 0;
    const gchar *body;
    JsonParser *parser;
    JsonObject *root;

    if (!applet || request->serial != applet->request_serial ||
        !applet->weather)
    {
        g_clear_error(&error);
        g_clear_pointer(&bytes, g_bytes_unref);
        auxiliary_request_free(request);
        return;
    }
    if (!bytes)
    {
        g_warning("%s: auxiliary data request failed: %s", APP_NAME,
                  error ? error->message : "unknown error");
        g_clear_error(&error);
        auxiliary_request_free(request);
        return;
    }
    if (soup_message_get_status(request->message) >= 400)
    {
        g_warning("%s: auxiliary data provider returned HTTP %u", APP_NAME,
                  soup_message_get_status(request->message));
        g_bytes_unref(bytes);
        auxiliary_request_free(request);
        return;
    }
    body = g_bytes_get_data(bytes, &length);
    parser = json_parser_new();
    if (!json_parser_load_from_data(parser, body, (gssize) length, &error) ||
        !JSON_NODE_HOLDS_OBJECT(json_parser_get_root(parser)))
    {
        g_warning("%s: invalid auxiliary data response: %s", APP_NAME,
                  error ? error->message : "not a JSON object");
        g_clear_error(&error);
        g_object_unref(parser);
        g_bytes_unref(bytes);
        auxiliary_request_free(request);
        return;
    }
    root = json_node_get_object(json_parser_get_root(parser));
    if (request->moon)
    {
        JsonObject *properties =
            json_object_get_object_member(root, "properties");
        JsonObject *moonrise = properties
            ? json_object_get_object_member(properties, "moonrise") : NULL;
        JsonObject *moonset = properties
            ? json_object_get_object_member(properties, "moonset") : NULL;
        applet->weather->moon_phase =
            json_number(properties, "moonphase", NAN);
        g_free(applet->weather->moonrise);
        g_free(applet->weather->moonset);
        applet->weather->moonrise = g_strdup(json_string(moonrise, "time"));
        applet->weather->moonset = g_strdup(json_string(moonset, "time"));
    }
    else
    {
        JsonObject *current = json_object_get_object_member(root, "current");
        applet->weather->european_aqi =
            json_number(current, "european_aqi", NAN);
        applet->weather->birch_pollen =
            json_number(current, "birch_pollen", NAN);
        applet->weather->grass_pollen =
            json_number(current, "grass_pollen", NAN);
        applet->weather->alder_pollen =
            json_number(current, "alder_pollen", NAN);
        applet->weather->mugwort_pollen =
            json_number(current, "mugwort_pollen", NAN);
        applet->weather->ragweed_pollen =
            json_number(current, "ragweed_pollen", NAN);
        applet->weather->olive_pollen =
            json_number(current, "olive_pollen", NAN);
    }
    update_display(applet);
    g_object_unref(parser);
    g_bytes_unref(bytes);
    auxiliary_request_free(request);
}

static void
start_auxiliary_request(WeatherApplet *applet,
                        const gchar *url,
                        gboolean moon)
{
    SoupMessage *message = soup_message_new("GET", url);
    AuxiliaryRequest *request;

    if (!message)
        return;
    soup_message_headers_append(soup_message_get_request_headers(message),
                                "User-Agent", moon
                                ? APP_USER_AGENT " (MET Norway)"
                                : APP_USER_AGENT);
    request = g_new0(AuxiliaryRequest, 1);
    request->plugin = g_object_ref(applet->plugin);
    request->message = g_object_ref(message);
    request->serial = applet->request_serial;
    request->moon = moon;
    soup_session_send_and_read_async(applet->session, message,
                                     G_PRIORITY_DEFAULT, NULL,
                                     auxiliary_loaded, request);
    g_object_unref(message);
}

static void
fetch_auxiliary(WeatherApplet *applet)
{
    Place *place;
    gchar *latitude;
    gchar *longitude;
    gchar *url;

    if (!applet->weather || applet->places->len == 0)
        return;
    place = current_place(applet);
    if (!place)
        return;
    latitude = weather_coordinate_to_query(place->latitude);
    longitude = weather_coordinate_to_query(place->longitude);
    if (applet->show_air_quality)
    {
        url = g_strdup_printf(
            "https://air-quality-api.open-meteo.com/v1/air-quality?"
            "latitude=%s&longitude=%s&current=european_aqi,birch_pollen,"
            "grass_pollen,alder_pollen,mugwort_pollen,ragweed_pollen,"
            "olive_pollen&timezone=auto", latitude, longitude);
        start_auxiliary_request(applet, url, FALSE);
        g_free(url);
    }
    if (applet->show_moon)
    {
        gchar date[11] = "1970-01-01";
        gchar offset[10];
        gint seconds = applet->weather->utc_offset_seconds;
        gint absolute = ABS(seconds);
        const gchar *observed = applet->weather->observed_at;
        if (observed && strlen(observed) >= 10)
            memcpy(date, observed, 10);
        g_snprintf(offset, sizeof(offset), "%s%02d:%02d",
                   seconds < 0 ? "-" : "%2B",
                   absolute / 3600, absolute % 3600 / 60);
        url = g_strdup_printf(
            "https://api.met.no/weatherapi/sunrise/3.0/moon?"
            "lat=%s&lon=%s&date=%s&offset=%s",
            latitude, longitude, date, offset);
        start_auxiliary_request(applet, url, TRUE);
        g_free(url);
    }
    g_free(latitude);
    g_free(longitude);
}

static gboolean
point_in_warning_polygon(gdouble latitude,
                         gdouble longitude,
                         const gchar *text)
{
    gchar **vertices = g_strsplit_set(text ? text : "", " \t\r\n", -1);
    GArray *points = g_array_new(FALSE, FALSE, sizeof(gdouble) * 2);
    gboolean inside = FALSE;
    guint i;

    for (i = 0; vertices[i]; i++)
    {
        gchar **coordinates;
        gchar *end_lat;
        gchar *end_lon;
        gdouble point[2];
        if (!*vertices[i])
            continue;
        coordinates = g_strsplit(vertices[i], ",", 2);
        if (coordinates[0] && coordinates[1])
        {
            point[0] = g_ascii_strtod(coordinates[0], &end_lat);
            point[1] = g_ascii_strtod(coordinates[1], &end_lon);
            if (end_lat != coordinates[0] && *end_lat == '\0' &&
                end_lon != coordinates[1] && *end_lon == '\0')
                g_array_append_vals(points, point, 1);
        }
        g_strfreev(coordinates);
    }
    if (points->len >= 3)
    {
        gdouble (*point)[2] = (gdouble (*)[2]) points->data;
        guint j = points->len - 1;
        for (i = 0; i < points->len; j = i++)
        {
            if ((point[i][1] > longitude) != (point[j][1] > longitude) &&
                latitude < (point[j][0] - point[i][0]) *
                    (longitude - point[i][1]) /
                    (point[j][1] - point[i][1]) + point[i][0])
                inside = !inside;
        }
    }
    g_array_unref(points);
    g_strfreev(vertices);
    return inside;
}

static gboolean
warning_active(JsonObject *object,
               const gchar *start_key,
               const gchar *end_key)
{
    const gchar *end = json_string(object, end_key);
    GDateTime *expires = end ? g_date_time_new_from_iso8601(end, NULL) : NULL;
    gboolean active = !expires ||
        g_date_time_to_unix(expires) >= g_get_real_time() / G_USEC_PER_SEC;

    g_clear_pointer(&expires, g_date_time_unref);
    if (active && start_key)
    {
        const gchar *start = json_string(object, start_key);
        GDateTime *begins = start ? g_date_time_new_from_iso8601(start, NULL) : NULL;
        if (begins)
        {
            active = g_date_time_to_unix(begins) <=
                g_get_real_time() / G_USEC_PER_SEC + 24 * 60 * 60;
            g_date_time_unref(begins);
        }
    }
    return active;
}

static gint
warning_parameter_integer(JsonObject *object,
                          const gchar *name,
                          gint fallback)
{
    JsonArray *parameters = object
        ? json_object_get_array_member(object, "parameter") : NULL;
    guint i;

    for (i = 0; parameters && i < json_array_get_length(parameters); i++)
    {
        JsonObject *parameter = json_array_get_object_element(parameters, i);
        const gchar *value_name = json_string(parameter, "valueName");
        const gchar *value = json_string(parameter, "value");
        gchar *end;
        gint64 number;
        if (g_strcmp0(value_name, name) != 0 || !value)
            continue;
        number = g_ascii_strtoll(value, &end, 10);
        if (end != value && *end == '\0')
            return (gint) number;
    }
    return fallback;
}

static gchar *
warning_from_response(const gchar *body,
                     gsize length,
                     gint country,
                     gdouble latitude,
                     gdouble longitude,
                     guint *severity)
{
    JsonParser *parser = json_parser_new();
    GError *error = NULL;
    JsonNode *root_node;
    JsonObject *root;
    gchar *result = NULL;

    *severity = 0;
    if (!json_parser_load_from_data(parser, body, (gssize) length, &error))
    {
        g_clear_error(&error);
        g_object_unref(parser);
        return NULL;
    }
    root_node = json_parser_get_root(parser);
    if (!JSON_NODE_HOLDS_OBJECT(root_node))
    {
        g_object_unref(parser);
        return NULL;
    }
    root = json_node_get_object(root_node);
    if (country == 3)
    {
        JsonArray *features = json_object_get_array_member(root, "features");
        guint i;
        for (i = 0; features && i < json_array_get_length(features); i++)
        {
            JsonObject *feature = json_array_get_object_element(features, i);
            JsonObject *properties = feature
                ? json_object_get_object_member(feature, "properties") : NULL;
            const gchar *title = json_string(properties, "HEADLINE");
            const gchar *event = json_string(properties, "EVENT");
            const gchar *level = json_string(properties, "SEVERITY");
            const gchar *severity_text = level ? level : "Minor";
            if (!properties ||
                !warning_active(properties, "ONSET", "EXPIRES"))
                continue;
            *severity = g_strcmp0(severity_text, "Extreme") == 0 ? 4
                : g_strcmp0(severity_text, "Severe") == 0 ? 3
                : g_strcmp0(severity_text, "Moderate") == 0 ? 2 : 1;
            result = g_strdup(title && *title ? title
                               : event && *event ? event : "DWD-Wetterwarnung");
            break;
        }
    }
    else if (country == 2)
    {
        JsonObject *properties = json_object_get_object_member(root, "properties");
        JsonArray *warnings = properties
            ? json_object_get_array_member(properties, "warnings") : NULL;
        guint i;
        for (i = 0; warnings && i < json_array_get_length(warnings); i++)
        {
            JsonObject *warning = json_array_get_object_element(warnings, i);
            JsonObject *details = warning
                ? json_object_get_object_member(warning, "properties") : NULL;
            if (!details)
                details = warning;
            const gchar *text = json_string(details, "text");
            gint64 level = (gint64) json_number(details, "warnstufeid", 1);
            if (!details || !text || !*text)
                continue;
            *severity = (guint) CLAMP(level, 1, 4);
            result = g_strdup(text);
            break;
        }
    }
    else
    {
        JsonArray *warnings = json_object_get_array_member(root, "warnings");
        guint i;
        for (i = 0; warnings && i < json_array_get_length(warnings); i++)
        {
            JsonObject *entry = json_array_get_object_element(warnings, i);
            JsonObject *alert = entry
                ? json_object_get_object_member(entry, "alert") : NULL;
            const gchar *status = json_string(alert, "status");
            const gchar *message_type = json_string(alert, "msgType");
            JsonArray *infos = alert
                ? json_object_get_array_member(alert, "info") : NULL;
            JsonObject *info = infos && json_array_get_length(infos) > 0
                ? json_array_get_object_element(infos, 0) : NULL;
            JsonArray *areas = info
                ? json_object_get_array_member(info, "area") : NULL;
            gboolean covers_location = FALSE;
            guint j;
            const gchar *title;
            if (!info || g_strcmp0(status, "Actual") != 0 ||
                g_strcmp0(message_type, "Cancel") == 0 ||
                !warning_active(info, "onset", "expires"))
                continue;
            for (j = 0; areas && j < json_array_get_length(areas); j++)
            {
                JsonObject *area = json_array_get_object_element(areas, j);
                JsonArray *polygons = area
                    ? json_object_get_array_member(area, "polygon") : NULL;
                guint k;
                for (k = 0; polygons && k < json_array_get_length(polygons); k++)
                {
                    JsonNode *polygon_node = json_array_get_element(polygons, k);
                    if (JSON_NODE_HOLDS_VALUE(polygon_node) &&
                        point_in_warning_polygon(latitude, longitude,
                            json_node_get_string(polygon_node)))
                    {
                        covers_location = TRUE;
                        break;
                    }
                }
                if (covers_location)
                    break;
            }
            if (!covers_location)
                continue;
            *severity = (guint) CLAMP(
                warning_parameter_integer(info, "awareness_level", 2) - 1,
                1, 4);
            title = json_string(info, "event");
            if (!title || !*title)
                title = json_string(info, "headline");
            result = g_strdup(title && *title
                              ? title : "MeteoSchweiz-Wetterwarnung");
            break;
        }
    }
    g_object_unref(parser);
    return result;
}

static void
alert_request_free(AlertRequest *request)
{
    g_object_unref(request->message);
    g_object_unref(request->plugin);
    g_free(request);
}

static void
alerts_loaded(GObject *source,
              GAsyncResult *result,
              gpointer user_data)
{
    AlertRequest *request = user_data;
    WeatherApplet *applet = get_applet(request->plugin);
    GError *error = NULL;
    GBytes *bytes = soup_session_send_and_read_finish(SOUP_SESSION(source),
                                                       result, &error);

    if (applet && request->serial == applet->request_serial &&
        applet->warnings_enabled)
    {
        if (!bytes)
        {
            g_warning("%s: official warning request failed: %s", APP_NAME,
                      error ? error->message : "unknown error");
        }
        else if (soup_message_get_status(request->message) < 400)
        {
            gsize length;
            const gchar *body = g_bytes_get_data(bytes, &length);
            guint severity = 0;
            gchar *title = warning_from_response(body, length, request->country,
                request->latitude, request->longitude, &severity);
            g_free(applet->official_warning);
            applet->official_warning = title
                ? (use_english(applet)
                   ? g_strdup_printf("Official %s alert (level %u): %s",
                       request->country == 1 ? "MeteoAlarm" :
                       request->country == 2 ? "GeoSphere" : "DWD",
                       severity, title)
                   : g_strdup_printf("Amtliche %s-Warnung (Stufe %u): %s",
                       request->country == 1 ? "MeteoAlarm" :
                       request->country == 2 ? "GeoSphere" : "DWD",
                       severity, title))
                : NULL;
            if (title && applet->notifications_enabled &&
                severity >= applet->notification_level &&
                g_strcmp0(applet->last_notification, applet->official_warning) != 0)
            {
                gchar *argv[] = { "notify-send", "TuX-Wetter",
                                  applet->official_warning, NULL };
                GError *spawn_error = NULL;
                if (!g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH,
                                   NULL, NULL, NULL, &spawn_error))
                {
                    g_warning("%s: could not send desktop notification: %s",
                              APP_NAME, spawn_error->message);
                    g_clear_error(&spawn_error);
                }
                g_free(applet->last_notification);
                applet->last_notification = g_strdup(applet->official_warning);
            }
            g_free(title);
            update_display(applet);
        }
        else
            g_warning("%s: warning provider returned HTTP %u", APP_NAME,
                      soup_message_get_status(request->message));
    }
    g_clear_error(&error);
    g_clear_pointer(&bytes, g_bytes_unref);
    alert_request_free(request);
}

static void
fetch_alerts(WeatherApplet *applet)
{
    Place *place = current_place(applet);
    gchar *latitude;
    gchar *longitude;
    gchar *url = NULL;
    gint country;
    SoupMessage *message;
    AlertRequest *request;

    if (!applet->warnings_enabled || !place)
        return;
    latitude = weather_coordinate_to_query(place->latitude);
    longitude = weather_coordinate_to_query(place->longitude);
    if (place->latitude >= 45.8 && place->latitude <= 47.85 &&
        place->longitude >= 5.9 && place->longitude <= 10.5)
    {
        country = 1;
        url = g_strdup("https://feeds.meteoalarm.org/api/v1/warnings/feeds-switzerland");
    }
    else if (place->latitude >= 46.3 && place->latitude <= 49.1 &&
             place->longitude >= 9.5 && place->longitude <= 17.2)
    {
        country = 2;
        url = g_strdup_printf(
            "https://warnungen.zamg.at/wsapp/api/getWarningsForCoords?"
            "lon=%s&lat=%s&lang=de", longitude, latitude);
    }
    else if (place->latitude >= 47.2 && place->latitude <= 55.1 &&
             place->longitude >= 5.8 && place->longitude <= 15.1)
    {
        gchar *point = g_strdup_printf("INTERSECTS(THE_GEOM,POINT(%s %s))",
                                       latitude, longitude);
        gchar *escaped = g_uri_escape_string(point, NULL, TRUE);
        country = 3;
        url = g_strdup_printf(
            "https://maps.dwd.de/geoserver/dwd/ows?service=WFS&version=2.0.0"
            "&request=GetFeature&typeName=dwd:Warnungen_Gemeinden"
            "&outputFormat=application%%2Fjson&propertyName=EVENT,SEVERITY,"
            "ONSET,EXPIRES,HEADLINE&CQL_FILTER=%s", escaped);
        g_free(escaped);
        g_free(point);
    }
    else
        country = 0;
    g_free(latitude);
    g_free(longitude);
    if (!country)
        return;
    message = soup_message_new("GET", url);
    g_free(url);
    if (!message)
        return;
    soup_message_headers_append(soup_message_get_request_headers(message),
                                "User-Agent", APP_USER_AGENT);
    request = g_new0(AlertRequest, 1);
    request->plugin = g_object_ref(applet->plugin);
    request->message = g_object_ref(message);
    request->serial = applet->request_serial;
    request->country = country;
    request->latitude = place->latitude;
    request->longitude = place->longitude;
    soup_session_send_and_read_async(applet->session, message,
                                     G_PRIORITY_DEFAULT, NULL,
                                     alerts_loaded, request);
    g_object_unref(message);
}

static void
auto_location_loaded(GObject *source,
                     GAsyncResult *result,
                     gpointer user_data)
{
    AutoLocationRequest *request = user_data;
    WeatherApplet *applet = get_applet(request->plugin);
    GError *error = NULL;
    GBytes *bytes = soup_session_send_and_read_finish(SOUP_SESSION(source),
                                                       result, &error);

    if (applet && applet->auto_location)
    {
        if (!bytes)
        {
            gtk_label_set_text(GTK_LABEL(applet->status),
                error ? error->message : "Automatische Ortung fehlgeschlagen");
            gtk_widget_show(applet->status);
            g_warning("%s: automatic location lookup failed: %s", APP_NAME,
                      error ? error->message : "unknown error");
        }
        else if (soup_message_get_status(request->message) >= 400)
        {
            gchar *message = g_strdup_printf(
                "Standortdienst antwortet mit HTTP %u",
                soup_message_get_status(request->message));
            gtk_label_set_text(GTK_LABEL(applet->status), message);
            gtk_widget_show(applet->status);
            g_warning("%s: %s", APP_NAME, message);
            g_free(message);
        }
        else
        {
            gsize length;
            const gchar *body = g_bytes_get_data(bytes, &length);
            JsonParser *parser = json_parser_new();
            if (json_parser_load_from_data(parser, body, (gssize) length,
                                           &error) &&
                JSON_NODE_HOLDS_OBJECT(json_parser_get_root(parser)))
            {
                JsonObject *root = json_node_get_object(
                    json_parser_get_root(parser));
                gdouble lat = json_number(root, "latitude", NAN);
                gdouble lon = json_number(root, "longitude", NAN);
                const gchar *city = json_string(root, "city");
                const gchar *region = json_string(root, "region");
                if (isfinite(lat) && isfinite(lon) &&
                    lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180)
                {
                    gchar *name = city && *city
                        ? g_strdup(city)
                        : g_strdup(region && *region ? region : "Automatischer Standort");
                    place_free(applet->auto_place);
                    applet->auto_place = place_new(name, lat, lon);
                    g_free(name);
                    save_settings(applet);
                    gtk_widget_hide(applet->status);
                    fetch_weather(applet);
                }
                else
                {
                    gtk_label_set_text(GTK_LABEL(applet->status),
                        "Standortdienst lieferte ungültige Koordinaten.");
                    gtk_widget_show(applet->status);
                }
            }
            else
            {
                gtk_label_set_text(GTK_LABEL(applet->status),
                    error ? error->message : "Ungültige Standortantwort");
                gtk_widget_show(applet->status);
            }
            g_clear_error(&error);
            g_object_unref(parser);
        }
    }
    g_clear_error(&error);
    g_clear_pointer(&bytes, g_bytes_unref);
    g_object_unref(request->message);
    g_object_unref(request->plugin);
    g_free(request);
}

static void
fetch_auto_location(WeatherApplet *applet)
{
    SoupMessage *message;
    AutoLocationRequest *request;

    if (!applet->auto_location)
        return;
    if (applet->auto_place)
    {
        fetch_weather(applet);
        return;
    }
    message = soup_message_new("GET", "https://get.geojs.io/v1/ip/geo.json");
    if (!message)
    {
        gtk_label_set_text(GTK_LABEL(applet->status),
                           "Standortabfrage konnte nicht vorbereitet werden.");
        gtk_widget_show(applet->status);
        return;
    }
    soup_message_headers_append(soup_message_get_request_headers(message),
                                "User-Agent", APP_USER_AGENT);
    request = g_new0(AutoLocationRequest, 1);
    request->plugin = g_object_ref(applet->plugin);
    request->message = g_object_ref(message);
    soup_session_send_and_read_async(applet->session, message,
                                     G_PRIORITY_DEFAULT, NULL,
                                     auto_location_loaded, request);
    g_object_unref(message);
}

static void
clear_weather_for_place_change(WeatherApplet *applet)
{
    clear_box(applet->hours_box);
    gtk_label_set_text(GTK_LABEL(applet->hours_title), "Nächste Stunden");
    weather_data_free(applet->weather);
    applet->weather = NULL;
    applet->selected_day = -1;
    gtk_label_set_text(GTK_LABEL(applet->panel_temperature), "--");
    gtk_label_set_text(GTK_LABEL(applet->temperature), "--");
    gtk_label_set_text(GTK_LABEL(applet->summary), "Lade Wetterdaten …");
    gtk_label_set_text(GTK_LABEL(applet->details), "");
    gtk_label_set_text(GTK_LABEL(applet->extras), "");
    {
        Place *place = current_place(applet);
        gtk_label_set_text(GTK_LABEL(applet->place_name),
                           place ? place->name : "Kein Ort ausgewählt");
    }
    gtk_label_set_text(GTK_LABEL(applet->warning), "");
    gtk_widget_hide(applet->warning);
    g_clear_pointer(&applet->official_warning, g_free);
    g_clear_pointer(&applet->last_notification, g_free);
}

static void
apply_theme(WeatherApplet *applet)
{
    static const struct
    {
        const gchar *name;
        const gchar *top;
        const gchar *bottom;
    } themes[] = {
        { "violett", "rgba(103,64,112,0.96)", "rgba(47,39,132,0.96)" },
        { "blau", "rgba(24,94,145,0.94)", "rgba(18,58,112,0.94)" },
        { "petrol", "rgba(8,124,131,0.94)", "rgba(7,86,94,0.94)" },
        { "gruen", "rgba(56,128,77,0.94)", "rgba(36,93,59,0.94)" },
        { "bordeaux", "rgba(140,61,87,0.94)", "rgba(97,43,74,0.94)" },
        { "sonnenuntergang", "rgba(160,91,67,0.94)", "rgba(100,52,85,0.94)" },
        { "graphit", "rgba(81,89,102,0.94)", "rgba(48,54,65,0.94)" },
        { "nacht", "rgba(26,39,58,0.94)", "rgba(16,24,39,0.94)" }
    };
    const gchar *top = themes[0].top;
    const gchar *bottom = themes[0].bottom;
    GtkCssProvider *provider;
    GtkStyleContext *context;
    gchar *css;
    guint i;

    for (i = 0; i < G_N_ELEMENTS(themes); i++)
    {
        if (g_strcmp0(applet->theme, themes[i].name) == 0)
        {
            top = themes[i].top;
            bottom = themes[i].bottom;
            break;
        }
    }

    css = g_strdup_printf(
        "menu#tux-wetter-popup {"
        " background-image: linear-gradient(145deg, %s 0%%, %s 100%%);"
        " border: 1px solid rgba(255,255,255,0.28);"
        " border-radius: 20px; color: #ffffff; padding: 12px; }"
        "menu#tux-wetter-popup > menuitem { padding: 0; margin: 0; background: none; border: 0; }"
        "menu#tux-wetter-popup label { color: #ffffff; }"
        "menu#tux-wetter-popup .weather-title, menu#tux-wetter-popup button.weather-title label { font-size: 24pt; font-weight: 600; }"
        "menu#tux-wetter-popup .weather-temperature { font-size: 42pt; font-weight: 300; }"
        "menu#tux-wetter-popup .weather-summary { font-size: 15pt; font-weight: 600; }"
        "menu#tux-wetter-popup .weather-value { font-weight: 600; }"
        "menu#tux-wetter-popup .weather-small { opacity: 0.82; font-size: 9pt; }"
        "menu#tux-wetter-popup .weather-day { font-weight: 600; }"
        "menu#tux-wetter-popup .weather-separator { background: rgba(255,255,255,0.30); min-height: 1px; }"
        "menu#tux-wetter-popup button { color: #ffffff; background: rgba(255,255,255,0.12);"
        " border: 1px solid rgba(255,255,255,0.20); border-radius: 8px; }"
        "menu#tux-wetter-popup button:hover { background: rgba(255,255,255,0.24); }"
        "menu#tux-wetter-popup levelbar trough { background: rgba(255,255,255,0.22);"
        " border-radius: 4px; min-height: 5px; }"
        "menu#tux-wetter-popup levelbar block.filled { background: #ffcf69; border-radius: 4px; }"
        "menu#tux-wetter-popup .weather-warning { color: #ffdf83; font-weight: 600; }"
        "menu#tux-wetter-popup .weather-source { opacity: 0.65; font-size: 8pt; }",
        top, bottom);
    provider = gtk_css_provider_new();
    if (!gtk_css_provider_load_from_data(provider, css, -1, NULL))
        g_warning("%s: could not load widget style", APP_NAME);
    context = gtk_widget_get_style_context(applet->popover);
    gtk_style_context_add_provider(context,
                                   GTK_STYLE_PROVIDER(provider),
                                   GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
    g_free(css);
}

static void
weather_loaded(GObject *source,
               GAsyncResult *result,
               gpointer user_data)
{
    WeatherRequest *request = user_data;
    WeatherApplet *applet = get_applet(request->plugin);
    GError *error = NULL;
    GBytes *bytes = soup_session_send_and_read_finish(SOUP_SESSION(source),
                                                       result, &error);
    gsize length = 0;
    const gchar *body;
    WeatherData *weather;

    if (!applet)
    {
        g_clear_error(&error);
        g_clear_pointer(&bytes, g_bytes_unref);
        g_object_unref(request->message);
        g_object_unref(request->plugin);
        g_free(request);
        return;
    }
    if (request->serial != applet->request_serial)
    {
        g_clear_error(&error);
        g_clear_pointer(&bytes, g_bytes_unref);
        g_object_unref(request->message);
        g_object_unref(request->plugin);
        g_free(request);
        return;
    }
    if (!bytes)
    {
        show_fetch_error(applet, error ? error->message : NULL);
        g_clear_error(&error);
        g_object_unref(request->message);
        g_object_unref(request->plugin);
        g_free(request);
        return;
    }
    body = g_bytes_get_data(bytes, &length);
    if (soup_message_get_status(request->message) >= 400)
    {
        gchar *message = weather_response_error(body, length,
                                                soup_message_get_status(request->message));
        show_fetch_error(applet, message);
        g_free(message);
        g_bytes_unref(bytes);
        g_object_unref(request->message);
        g_object_unref(request->plugin);
        g_free(request);
        return;
    }

    weather = weather_data_parse(body, length, &error);
    g_bytes_unref(bytes);
    if (!weather)
    {
        show_fetch_error(applet, error ? error->message : NULL);
        g_clear_error(&error);
        g_object_unref(request->message);
        g_object_unref(request->plugin);
        g_free(request);
        return;
    }

    clear_box(applet->hours_box);
    weather_data_free(applet->weather);
    applet->weather = weather;
    gtk_widget_hide(applet->status);
    update_display(applet);
    fetch_provider_current(applet);
    fetch_auxiliary(applet);
    fetch_alerts(applet);
    g_object_unref(request->message);
    g_object_unref(request->plugin);
    g_free(request);
}

static gboolean
set_provider_from_combo(WeatherApplet *applet,
                        GtkComboBox *combo)
{
    const gchar *id = gtk_combo_box_get_active_id(combo);
    gboolean changed = id && g_strcmp0(id, applet->provider) != 0;

    if (changed)
    {
        g_free(applet->provider);
        applet->provider = g_strdup(id);
    }
    return changed;
}

static GtkWidget *
provider_combo_new(const gchar *selected)
{
    GtkWidget *provider = gtk_combo_box_text_new();

    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(provider), "openmeteo",
                              "Open-Meteo");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(provider), "metno",
                              "MET Norway (yr.no)");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(provider), "dwd",
                              "DWD über Bright Sky");
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(provider), selected);
    return provider;
}

static void
preferences_changed(GtkWidget *widget,
                   gpointer user_data)
{
    GtkWidget *dialog = GTK_WIDGET(user_data);
    WeatherApplet *applet = g_object_get_data(G_OBJECT(dialog), "applet");
    GtkWidget *unit = g_object_get_data(G_OBJECT(dialog), "unit");
    GtkWidget *theme = g_object_get_data(G_OBJECT(dialog), "theme");
    GtkWidget *refresh = g_object_get_data(G_OBJECT(dialog), "refresh");
    GtkWidget *panel_icon = g_object_get_data(G_OBJECT(dialog), "panel-icon");
    GtkWidget *panel_temperature = g_object_get_data(G_OBJECT(dialog),
                                                     "panel-temperature");
    GtkWidget *details = g_object_get_data(G_OBJECT(dialog), "details");
    GtkWidget *forecast = g_object_get_data(G_OBJECT(dialog), "forecast");
    GtkWidget *forecast_days = g_object_get_data(G_OBJECT(dialog), "forecast-days");
    GtkWidget *saved_places = g_object_get_data(G_OBJECT(dialog),
                                                "saved-places");
    GtkWidget *provider = g_object_get_data(G_OBJECT(dialog), "provider");
    GtkWidget *air_quality = g_object_get_data(G_OBJECT(dialog), "air-quality");
    GtkWidget *moon = g_object_get_data(G_OBJECT(dialog), "moon");
    GtkWidget *measured = g_object_get_data(G_OBJECT(dialog), "measured");
    GtkWidget *auto_location = g_object_get_data(G_OBJECT(dialog), "auto-location");
    GtkWidget *warnings = g_object_get_data(G_OBJECT(dialog), "warnings");
    GtkWidget *notifications = g_object_get_data(G_OBJECT(dialog), "notifications");
    GtkWidget *notify_level = g_object_get_data(G_OBJECT(dialog), "notify-level");
    GtkWidget *language = g_object_get_data(G_OBJECT(dialog), "language");
    GtkWidget *animations = g_object_get_data(G_OBJECT(dialog), "animations");
    gchar *selected_theme;
    gint selected_place;
    gboolean place_changed;
    gboolean provider_changed;
    gboolean auto_location_changed;
    gboolean alerts_changed;
    gboolean language_changed;
    gchar *selected_language;

    (void) widget;
    if (!applet)
        return;

    applet->fahrenheit = gtk_combo_box_get_active(GTK_COMBO_BOX(unit)) == 1;
    applet->refresh_minutes = (guint) gtk_spin_button_get_value_as_int(
        GTK_SPIN_BUTTON(refresh));
    applet->show_panel_icon =
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(panel_icon));
    applet->show_panel_temperature =
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(panel_temperature));
    applet->show_details =
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(details));
    applet->show_forecast =
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(forecast));
    applet->forecast_days = (guint) gtk_spin_button_get_value_as_int(
        GTK_SPIN_BUTTON(forecast_days));
    applet->show_air_quality =
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(air_quality));
    applet->show_moon =
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(moon));
    applet->show_measured =
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(measured));
    applet->animations =
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(animations));
    auto_location_changed = applet->auto_location !=
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(auto_location));
    applet->auto_location =
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(auto_location));
    alerts_changed = applet->warnings_enabled !=
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(warnings)) ||
        applet->notifications_enabled !=
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(notifications));
    applet->warnings_enabled =
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(warnings));
    applet->notifications_enabled =
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(notifications));
    applet->notification_level = (guint) gtk_spin_button_get_value_as_int(
        GTK_SPIN_BUTTON(notify_level));
    selected_language = g_strdup(gtk_combo_box_get_active_id(
        GTK_COMBO_BOX(language)));
    language_changed = selected_language &&
        g_strcmp0(selected_language, applet->language) != 0;
    if (selected_language)
    {
        g_free(applet->language);
        applet->language = selected_language;
    }
    provider_changed = set_provider_from_combo(applet, GTK_COMBO_BOX(provider));
    selected_place = gtk_combo_box_get_active(GTK_COMBO_BOX(saved_places));
    place_changed = selected_place >= 0 &&
        (guint) selected_place < applet->places->len &&
        (guint) selected_place != applet->place_index;
    if (selected_place >= 0 &&
        (guint) selected_place < applet->places->len)
        applet->place_index = (guint) selected_place;
    if (place_changed && applet->auto_location)
    {
        applet->auto_location = FALSE;
        auto_location_changed = TRUE;
        g_signal_handlers_block_by_func(auto_location,
                                        G_CALLBACK(preferences_changed),
                                        dialog);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(auto_location), FALSE);
        g_signal_handlers_unblock_by_func(auto_location,
                                          G_CALLBACK(preferences_changed),
                                          dialog);
    }

    selected_theme = gtk_combo_box_text_get_active_text(
        GTK_COMBO_BOX_TEXT(theme));
    if (selected_theme)
    {
        g_free(applet->theme);
        applet->theme = selected_theme;
    }

    apply_theme(applet);
    apply_display_options(applet);
    set_animation_state(applet);
    if (auto_location_changed && applet->auto_location)
        fetch_auto_location(applet);
    else if (place_changed || provider_changed || auto_location_changed)
    {
        clear_weather_for_place_change(applet);
        fetch_weather(applet);
    }
    else if (applet->weather)
    {
        update_display(applet);
        fetch_auxiliary(applet);
    }
    if (alerts_changed)
    {
        if (!applet->warnings_enabled)
            g_clear_pointer(&applet->official_warning, g_free);
        update_display(applet);
        fetch_alerts(applet);
    }
    if (language_changed && applet->weather)
        update_display(applet);

    if (applet->refresh_source)
        g_source_remove(applet->refresh_source);
    if (applet->animation_source)
        g_source_remove(applet->animation_source);
    applet->refresh_source = g_timeout_add_seconds(
        applet->refresh_minutes * 60, refresh_timeout, applet);
    save_settings(applet);
}

static void
fetch_weather(WeatherApplet *applet)
{
    Place *place;
    gchar *latitude;
    gchar *longitude;
    gchar *url;
    SoupMessage *message;
    WeatherRequest *request;

    if (applet->places->len == 0)
        return;
    place = current_place(applet);
    if (!place)
        return;
    latitude = weather_coordinate_to_query(place->latitude);
    longitude = weather_coordinate_to_query(place->longitude);
    url = g_strdup_printf(
        "https://api.open-meteo.com/v1/forecast?"
        "latitude=%s&longitude=%s&current=temperature_2m,relative_humidity_2m,"
        "apparent_temperature,is_day,precipitation,weather_code,wind_speed_10m,"
        "wind_direction_10m,wind_gusts_10m&hourly=temperature_2m,weather_code,"
        "wind_gusts_10m,precipitation,precipitation_probability,is_day&daily=weather_code,temperature_2m_max,"
        "temperature_2m_min,precipitation_probability_max,precipitation_sum,"
        "snowfall_sum,sunrise,sunset,uv_index_max&timezone=auto&forecast_days=10",
        latitude, longitude);
    g_free(latitude);
    g_free(longitude);
    message = soup_message_new("GET", url);
    g_free(url);
    if (!message)
    {
        gtk_label_set_text(GTK_LABEL(applet->status),
                           "Wetterabfrage konnte nicht vorbereitet werden");
        gtk_widget_show(applet->status);
        return;
    }
    soup_message_headers_append(soup_message_get_request_headers(message),
                                "User-Agent", APP_USER_AGENT);
    gtk_label_set_text(GTK_LABEL(applet->status), "Lade Wetterdaten …");
    gtk_widget_show(applet->status);
    request = g_new0(WeatherRequest, 1);
    request->plugin = g_object_ref(applet->plugin);
    request->message = g_object_ref(message);
    request->serial = ++applet->request_serial;
    soup_session_send_and_read_async(applet->session, message,
                                     G_PRIORITY_DEFAULT, NULL,
                                     weather_loaded,
                                     request);
    g_object_unref(message);
}

static gboolean
refresh_timeout(gpointer user_data)
{
    fetch_weather(user_data);
    return G_SOURCE_CONTINUE;
}

static void
change_place(GtkButton *button,
             gpointer user_data)
{
    WeatherApplet *applet = user_data;
    gint direction = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button),
                                                       "direction"));
    gint count = (gint) applet->places->len;

    if (count < 2)
    {
        if (applet->auto_location)
        {
            applet->auto_location = FALSE;
            save_settings(applet);
            clear_weather_for_place_change(applet);
            fetch_weather(applet);
        }
        return;
    }
    applet->auto_location = FALSE;
    applet->place_index = (guint) ((gint) applet->place_index +
                                  (direction > 0 ? 1 : count - 1)) % (guint) count;
    save_settings(applet);
    clear_weather_for_place_change(applet);
    fetch_weather(applet);
}

static gint
compare_versions(const gchar *a,
                 const gchar *b)
{
    if (*a == 'v' || *a == 'V')
        a++;
    if (*b == 'v' || *b == 'V')
        b++;
    while (*a || *b)
    {
        gchar *end_a;
        gchar *end_b;
        guint64 na = g_ascii_strtoull(a, &end_a, 10);
        guint64 nb = g_ascii_strtoull(b, &end_b, 10);

        if (na != nb)
            return na > nb ? 1 : -1;
        if (end_a == a && end_b == b)
            break;
        a = *end_a == '.' ? end_a + 1 : end_a;
        b = *end_b == '.' ? end_b + 1 : end_b;
    }
    return 0;
}

static void show_update_dialog(WeatherApplet *applet);

static void
open_release_page(WeatherApplet *applet)
{
    GError *error = NULL;

    gtk_menu_popdown(GTK_MENU(applet->popover));
    if (!g_app_info_launch_default_for_uri(RELEASES_PAGE, NULL, &error))
    {
        g_warning("%s: cannot open release page: %s", APP_NAME, error->message);
        g_clear_error(&error);
    }
}

static void
start_update(WeatherApplet *applet)
{
    static const gchar script[] =
        "file=$(mktemp) || exit 1; trap 'rm -f \"$file\"' EXIT; "
        "if curl -fsSL -o \"$file\" \"https://raw.githubusercontent.com/19nkn80/Tux-Wetter-XFCE4/$1/update-user.sh\" && "
        "sh \"$file\" \"$1\"; then :; else printf '\\nUpdate fehlgeschlagen.\\n'; fi; "
        "printf '\\nZum Schließen Enter drücken …'; read -r _";
    const gchar *terminals[] = { "xfce4-terminal", "x-terminal-emulator", "xterm" };
    guint i;

    gtk_menu_popdown(GTK_MENU(applet->popover));
    if (!applet->update_tag || !*applet->update_tag ||
        strspn(applet->update_tag,
               "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")
            != strlen(applet->update_tag))
    {
        open_release_page(applet);
        return;
    }
    for (i = 0; i < G_N_ELEMENTS(terminals); i++)
    {
        gchar *path = g_find_program_in_path(terminals[i]);
        gchar *argv[] = { "setsid", path, i == 0 ? "-x" : "-e", "sh", "-c",
                          (gchar *) script, "sh", applet->update_tag, NULL };
        gboolean started;

        if (!path)
            continue;
        started = g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH,
                                NULL, NULL, NULL, NULL);
        g_free(path);
        if (started)
            return;
    }
    open_release_page(applet);
}

static void
update_dialog_response(GtkDialog *dialog,
                       gint response,
                       gpointer user_data)
{
    WeatherApplet *applet = user_data;

    applet->update_dialog = NULL;
    gtk_widget_destroy(GTK_WIDGET(dialog));
    if (response == GTK_RESPONSE_ACCEPT)
        start_update(applet);
}

static void
show_update_dialog(WeatherApplet *applet)
{
    gboolean english = use_english(applet);
    GtkWidget *dialog;

    if (!applet->update_version)
        return;
    gtk_menu_popdown(GTK_MENU(applet->popover));
    if (applet->update_dialog)
    {
        gtk_window_present(GTK_WINDOW(applet->update_dialog));
        return;
    }
    dialog = gtk_message_dialog_new(NULL, 0, GTK_MESSAGE_QUESTION,
                                    GTK_BUTTONS_NONE, "%s",
                                    english ? "Update available" :
                                    "Update verfügbar");
    gtk_message_dialog_format_secondary_text(
        GTK_MESSAGE_DIALOG(dialog),
        english ? "TuX-Wetter %s is available (installed: %s). Update now?" :
        "TuX-Wetter %s ist verfügbar (installiert: %s). Jetzt updaten?",
        applet->update_version, APP_VERSION);
    gtk_dialog_add_button(GTK_DIALOG(dialog), english ? "Cancel" : "Abbrechen",
                          GTK_RESPONSE_CANCEL);
    gtk_dialog_add_button(GTK_DIALOG(dialog), english ? "Update" : "Updaten",
                          GTK_RESPONSE_ACCEPT);
    gtk_window_set_keep_above(GTK_WINDOW(dialog), TRUE);
    applet->update_dialog = dialog;
    g_signal_connect(dialog, "response", G_CALLBACK(update_dialog_response), applet);
    gtk_widget_show_all(dialog);
}

static void
show_info_message(const gchar *text, gboolean error)
{
    GtkWidget *dialog = gtk_message_dialog_new(
        NULL, 0, error ? GTK_MESSAGE_ERROR : GTK_MESSAGE_INFO,
        GTK_BUTTONS_CLOSE, "%s", text);
    g_signal_connect_swapped(dialog, "response", G_CALLBACK(gtk_widget_destroy), dialog);
    gtk_widget_show(dialog);
}

static void
set_update_result(WeatherApplet *applet,
                  const gchar *latest,
                  const gchar *error_text,
                  gboolean manual,
                  gboolean show_result)
{
    gchar *text = NULL;
    gboolean english = use_english(applet);

    g_clear_pointer(&applet->update_version, g_free);
    g_clear_pointer(&applet->update_tag, g_free);
    if (latest && compare_versions(latest, APP_VERSION) > 0)
    {
        const gchar *clean = (latest[0] == 'v' || latest[0] == 'V') ? latest + 1 : latest;
        applet->update_version = g_strdup(clean);
        applet->update_tag = g_strdup(latest);
        text = g_strdup_printf(english ? "Update available: %s (installed: %s)" :
                               "Update verfügbar: %s (installiert: %s)",
                               clean, APP_VERSION);
        gtk_button_set_label(GTK_BUTTON(applet->update_link), text);
        gtk_widget_show(applet->update_link);
        g_free(text);
        text = g_strdup_printf(english ? "Update available: %s" :
                               "Update verfügbar: %s", clean);
        if (show_result || g_strcmp0(applet->notified_tag, latest) != 0)
        {
            g_free(applet->notified_tag);
            applet->notified_tag = g_strdup(latest);
            show_update_dialog(applet);
        }
    }
    else
    {
        gtk_widget_hide(applet->update_link);
        text = g_strdup(error_text ? error_text :
                        (english ? "You are using the latest version." :
                         "Du verwendest die aktuelle Version."));
    }
    if (manual && applet->update_status)
        gtk_label_set_text(GTK_LABEL(applet->update_status), text);
    if (show_result && (!latest || compare_versions(latest, APP_VERSION) <= 0))
        show_info_message(text, error_text != NULL);
    g_free(text);
}

typedef struct
{
    XfcePanelPlugin *plugin;
    SoupMessage *message;
    gboolean manual;
    gboolean show_result;
} UpdateRequest;

static gboolean
is_version_tag(const gchar *tag)
{
    const gchar *p = tag;

    if (!p)
        return FALSE;
    if (*p == 'v' || *p == 'V')
        p++;
    if (!g_ascii_isdigit(*p))
        return FALSE;
    while (*p)
    {
        if (g_ascii_isdigit(*p))
            p++;
        else if (*p == '.' && g_ascii_isdigit(p[1]))
            p++;
        else
            return FALSE;
    }
    return TRUE;
}

static gchar *
latest_release_tag(GBytes *bytes, GError **error)
{
    JsonParser *parser = json_parser_new();
    gsize length;
    const gchar *body = g_bytes_get_data(bytes, &length);
    gchar *latest = NULL;

    if (json_parser_load_from_data(parser, body, (gssize) length, error))
    {
        JsonNode *root = json_parser_get_root(parser);
        if (root && JSON_NODE_HOLDS_OBJECT(root))
        {
            const gchar *tag = json_string(json_node_get_object(root), "tag_name");
            if (is_version_tag(tag))
                latest = g_strdup(tag);
        }
        if (!latest)
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                                "Latest release has no valid numeric version tag");
    }
    g_object_unref(parser);
    return latest;
}

static void
update_loaded(GObject *source,
              GAsyncResult *result,
              gpointer user_data)
{
    UpdateRequest *request = user_data;
    WeatherApplet *applet = get_applet(request->plugin);
    GError *error = NULL;
    GBytes *bytes = soup_session_send_and_read_finish(SOUP_SESSION(source),
                                                       result, &error);

    if (applet)
    {
        gchar *latest = NULL;
        const gchar *failure = NULL;
        gboolean english = use_english(applet);

        if (!bytes || !SOUP_STATUS_IS_SUCCESSFUL(soup_message_get_status(request->message)))
        {
            failure = english ? "Update check failed." :
                "Update-Prüfung fehlgeschlagen.";
            g_warning("%s: update check failed: %s (HTTP %u)", APP_NAME,
                      error ? error->message : "HTTP request failed",
                      soup_message_get_status(request->message));
        }
        else
        {
            latest = latest_release_tag(bytes, &error);
            if (!latest)
            {
                failure = english ? "Invalid latest release response." :
                    "Ungültige Antwort zum neuesten Release.";
                g_warning("%s: invalid latest release response: %s",
                          APP_NAME, error->message);
            }
        }
        if (!failure)
        {
            applet->last_update_check = g_get_real_time() / G_USEC_PER_SEC;
            save_settings(applet);
        }
        set_update_result(applet, latest, failure, request->manual,
                          request->show_result);
        g_free(latest);
    }
    if (bytes)
        g_bytes_unref(bytes);
    g_clear_error(&error);
    g_object_unref(request->message);
    g_object_unref(request->plugin);
    g_free(request);
}

static void
check_for_updates(WeatherApplet *applet,
                  gboolean manual,
                  gboolean show_result)
{
    SoupMessage *message;
    UpdateRequest *request;
    SoupMessageHeaders *headers;

    if (!manual)
    {
        if (!applet->update_check_enabled)
            return;
    }
    message = soup_message_new("GET", LATEST_RELEASE_URL);
    if (!message)
    {
        g_warning("%s: cannot prepare update check", APP_NAME);
        set_update_result(applet, NULL, use_english(applet)
                          ? "Update check failed." : "Update-Prüfung fehlgeschlagen.",
                          manual, show_result);
        return;
    }
    headers = soup_message_get_request_headers(message);
    soup_message_headers_append(headers, "User-Agent", APP_USER_AGENT);
    soup_message_headers_append(headers, "Accept", "application/vnd.github+json");
    request = g_new0(UpdateRequest, 1);
    request->plugin = g_object_ref(applet->plugin);
    request->message = g_object_ref(message);
    request->manual = manual;
    request->show_result = show_result;
    soup_session_send_and_read_async(applet->session, message,
                                     G_PRIORITY_DEFAULT, NULL,
                                     update_loaded, request);
    g_object_unref(message);
}

static void header_button_action(GtkWidget *button, WeatherApplet *applet);

static gboolean
pointer_over_widget(GtkWidget *widget,
                    GdkEventButton *event)
{
    GdkWindow *window = gtk_widget_get_window(widget);
    GtkAllocation allocation;
    gint x;
    gint y;

    if (!window || !gtk_widget_get_mapped(widget))
        return FALSE;
    gdk_window_get_origin(window, &x, &y);
    gtk_widget_get_allocation(widget, &allocation);
    if (!gtk_widget_get_has_window(widget))
    {
        x += allocation.x;
        y += allocation.y;
    }
    return event->x_root >= x && event->x_root < x + allocation.width &&
        event->y_root >= y && event->y_root < y + allocation.height;
}

static gboolean
pointer_over_version_link(GtkWidget *label,
                          GdkEventButton *event)
{
    GdkWindow *window = gtk_widget_get_window(label);
    const gchar *text = gtk_label_get_text(GTK_LABEL(label));
    const gchar *link = strstr(text, "Mastertac");
    gint x, y, offset_x, offset_y, index, trailing;

    if (!window || !gtk_widget_get_mapped(label) || !link ||
        !pointer_over_widget(label, event))
        return FALSE;
    gdk_window_get_origin(window, &x, &y);
    gtk_label_get_layout_offsets(GTK_LABEL(label), &offset_x, &offset_y);
    if (!pango_layout_xy_to_index(gtk_label_get_layout(GTK_LABEL(label)),
                                  (event->x_root - x - offset_x) * PANGO_SCALE,
                                  (event->y_root - y - offset_y) * PANGO_SCALE,
                                  &index, &trailing))
        return FALSE;
    return index >= link - text && index < link - text + (gint) strlen("Mastertac");
}

static gboolean
menu_button_event(GtkWidget *menu,
                  GdkEventButton *event,
                  gpointer user_data)
{
    WeatherApplet *applet = user_data;
    GtkWidget *buttons[] = { applet->prev_button, applet->next_button,
                             applet->settings_button, applet->update_link };
    guint i;
    (void) menu;

    if (event->button == 1 && applet->version_label &&
        pointer_over_version_link(applet->version_label, event))
    {
        if (event->type == GDK_BUTTON_RELEASE)
        {
            gboolean handled = FALSE;
            gtk_menu_popdown(GTK_MENU(applet->popover));
            g_signal_emit_by_name(applet->version_label, "activate-link",
                                  ORIGINAL_RELEASES_URL, &handled);
        }
        return TRUE;
    }
    for (i = 0; i < G_N_ELEMENTS(buttons); i++)
    {
        if (!buttons[i] || !gtk_widget_get_visible(buttons[i]) ||
            !pointer_over_widget(buttons[i], event))
            continue;
        if (event->button == 1 && event->type == GDK_BUTTON_RELEASE)
            header_button_action(buttons[i], applet);
        return TRUE;
    }
    return FALSE;
}

static void
header_button_action(GtkWidget *button,
                     WeatherApplet *applet)
{
    gint action = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "action"));

    if (action == 0)
    {
        gtk_menu_popdown(GTK_MENU(applet->popover));
        show_preferences(applet);
    }
    else if (action == 2)
        show_update_dialog(applet);
    else
        change_place(GTK_BUTTON(button), applet);
}

static void
update_check_now_clicked(GtkButton *button,
                         gpointer user_data)
{
    WeatherApplet *applet = user_data;
    (void) button;
    if (applet->update_status)
        gtk_label_set_text(GTK_LABEL(applet->update_status),
                           use_english(applet) ? "Checking …" : "Prüfe …");
    check_for_updates(applet, TRUE, FALSE);
}

static const gchar *
moon_symbol(gdouble phase)
{
    static const gchar *symbols[] = { "🌑", "🌒", "🌓", "🌔",
                                      "🌕", "🌖", "🌗", "🌘" };
    gdouble normalized = fmod(phase, 360.0);

    if (normalized < 0)
        normalized += 360.0;
    return symbols[((guint) floor((normalized + 22.5) / 45.0)) % 8];
}

static void
copy_values_response(GtkDialog *dialog, gint response, gpointer user_data)
{
    GtkWidget **checks = g_object_get_data(G_OBJECT(dialog), "weather-checks");
    GString *text = g_string_new(NULL);
    guint i;

    (void) user_data;
    if (response == GTK_RESPONSE_ACCEPT)
    {
        for (i = 0; i < 5; i++)
            if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(checks[i])))
            {
                if (text->len)
                    g_string_append_c(text, '\n');
                g_string_append(text, gtk_button_get_label(GTK_BUTTON(checks[i])));
            }
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD),
                               text->str, (gint) text->len);
    }
    g_string_free(text, TRUE);
    gtk_widget_destroy(GTK_WIDGET(dialog));
}

static GtkWidget *
make_copy_values_dialog(WeatherApplet *applet)
{
    const WeatherData *weather = applet->weather;
    gboolean english = use_english(applet);
    GtkWidget *dialog = gtk_dialog_new_with_buttons(
        english ? "Copy values" : "Werte kopieren", NULL,
        GTK_DIALOG_DESTROY_WITH_PARENT,
        english ? "Cancel" : "Abbrechen", GTK_RESPONSE_CANCEL,
        english ? "Copy" : "Kopieren", GTK_RESPONSE_ACCEPT, NULL);
    GtkWidget **checks = g_new0(GtkWidget *, 5);
    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    gchar *lines[5];
    guint i;

    lines[0] = weather && isfinite(weather->temperature)
        ? g_strdup_printf("🌡️ Temp: %+.0f°%s",
                          applet->fahrenheit ? weather->temperature * 9.0 / 5.0 + 32.0
                                             : weather->temperature,
                          applet->fahrenheit ? "F" : "C")
        : g_strdup("🌡️ Temp: —");
    lines[1] = g_strdup_printf("☁️ %s: %s", english ? "Clouds" : "Wolken",
                               weather && weather->weather_code >= 0
                               ? (english ? weather_description_english(weather->weather_code,
                                                                         weather->is_day)
                                          : weather_description(weather->weather_code,
                                                                weather->is_day))
                               : "—");
    lines[2] = weather && isfinite(weather->wind_speed)
        ? g_strdup_printf("💨 Wind: %s%.0f km/h", wind_arrow(weather->wind_direction),
                          weather->wind_speed)
        : g_strdup("💨 Wind: —");
    lines[3] = weather && isfinite(weather->humidity)
        ? g_strdup_printf("💧 %s: %.0f%%", english ? "Humidity" : "Feuchte",
                          weather->humidity)
        : g_strdup_printf("💧 %s: —", english ? "Humidity" : "Feuchte");
    lines[4] = g_strdup_printf("🌙 %s: %s", english ? "Moon" : "Mond",
                               weather && isfinite(weather->moon_phase)
                               ? moon_symbol(weather->moon_phase) : "—");
    for (i = 0; i < G_N_ELEMENTS(lines); i++)
    {
        checks[i] = gtk_check_button_new_with_label(lines[i]);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(checks[i]), TRUE);
        gtk_box_pack_start(GTK_BOX(content), checks[i], FALSE, FALSE, 4);
        g_free(lines[i]);
    }
    g_object_set_data_full(G_OBJECT(dialog), "weather-checks", checks, g_free);
    g_signal_connect(dialog, "response", G_CALLBACK(copy_values_response), NULL);
    return dialog;
}

static void
copy_values_menu_activated(GtkMenuItem *item, gpointer user_data)
{
    GtkWidget *dialog = make_copy_values_dialog(user_data);
    (void) item;
    gtk_widget_show_all(dialog);
}

static void
update_menu_activated(GtkMenuItem *item, gpointer user_data)
{
    (void) item;
    check_for_updates(user_data, TRUE, TRUE);
}

static void
project_menu_activated(GtkMenuItem *item, gpointer user_data)
{
    WeatherApplet *applet = user_data;
    GError *error = NULL;
    (void) item;

    if (!g_app_info_launch_default_for_uri(PROJECT_PAGE, NULL, &error))
    {
        gchar *message = g_strdup_printf(
            use_english(applet) ? "Could not open GitHub: %s" :
                                  "GitHub konnte nicht geöffnet werden: %s",
            error->message);
        g_warning("%s: %s", APP_NAME, message);
        show_info_message(message, TRUE);
        g_free(message);
        g_clear_error(&error);
    }
}

static void
add_context_menu_items(WeatherApplet *applet)
{
    gboolean english = use_english(applet);
    const struct {
        const gchar *label;
        GCallback callback;
    } actions[] = {
        { english ? "Copy values" : "Werte kopieren",
          G_CALLBACK(copy_values_menu_activated) },
        { english ? "Check for GitHub updates" : "Nach GitHub-Updates suchen",
          G_CALLBACK(update_menu_activated) },
        { english ? "Open GitHub project" : "GitHub-Projekt öffnen",
          G_CALLBACK(project_menu_activated) }
    };
    guint i;

    for (i = 0; i < G_N_ELEMENTS(actions); i++)
    {
        GtkWidget *item = gtk_menu_item_new_with_label(actions[i].label);
        g_signal_connect(item, "activate", actions[i].callback, applet);
        gtk_widget_show(item);
        xfce_panel_plugin_menu_insert_item(applet->plugin, GTK_MENU_ITEM(item));
    }
}

static void
update_enabled_toggled(GtkToggleButton *toggle,
                       gpointer user_data)
{
    WeatherApplet *applet = user_data;
    applet->update_check_enabled = gtk_toggle_button_get_active(toggle);
    save_settings(applet);
}

static void
update_status_destroyed(GtkWidget *widget,
                        gpointer user_data)
{
    WeatherApplet *applet = user_data;
    (void) widget;
    applet->update_status = NULL;
}

static gboolean
panel_size_changed(XfcePanelPlugin *plugin,
                  gint size,
                  gpointer user_data)
{
    WeatherApplet *applet = user_data;
    (void) size;
    gtk_image_set_pixel_size(GTK_IMAGE(applet->panel_image),
                             xfce_panel_plugin_get_icon_size(plugin) + 4);
    return TRUE;
}

static void
add_separator(GtkWidget *box)
{
    GtkWidget *separator = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_style_context_add_class(gtk_widget_get_style_context(separator),
                                "weather-separator");
    gtk_box_pack_start(GTK_BOX(box), separator, FALSE, FALSE, 1);
}

static void
set_label_points(GtkWidget *label,
                 gint points)
{
    PangoAttrList *attributes = pango_attr_list_new();

    pango_attr_list_insert(attributes,
                           pango_attr_size_new(points * PANGO_SCALE));
    pango_attr_list_insert(attributes,
                           pango_attr_weight_new(PANGO_WEIGHT_SEMIBOLD));
    gtk_label_set_attributes(GTK_LABEL(label), attributes);
    pango_attr_list_unref(attributes);
}

static GtkWidget *
build_popover(WeatherApplet *applet)
{
    gboolean english = use_english(applet);
    GtkWidget *outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *previous = gtk_button_new_with_label("‹");
    GtkWidget *next = gtk_button_new_with_label("›");
    GtkWidget *settings = gtk_button_new_with_label("⚙");
    GtkWidget *current = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
    GtkWidget *current_text = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    GtkWidget *icon_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *footer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *version;
    GtkWidget *menu = gtk_menu_new();
    GtkWidget *item = gtk_menu_item_new();

    applet->update_link = gtk_button_new();
    gtk_button_set_relief(GTK_BUTTON(applet->update_link), GTK_RELIEF_NONE);
    gtk_widget_set_halign(applet->update_link, GTK_ALIGN_CENTER);
    applet->popover = menu;
    gtk_widget_set_name(menu, "tux-wetter-popup");
    gtk_menu_set_reserve_toggle_size(GTK_MENU(menu), FALSE);
    gtk_menu_item_set_reserve_indicator(GTK_MENU_ITEM(item), FALSE);
    gtk_container_add(GTK_CONTAINER(item), outer);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    gtk_widget_set_size_request(menu, 500, -1);

    g_object_set_data(G_OBJECT(previous), "direction", GINT_TO_POINTER(-1));
    g_object_set_data(G_OBJECT(next), "direction", GINT_TO_POINTER(1));
    g_object_set_data(G_OBJECT(previous), "action", GINT_TO_POINTER(1));
    g_object_set_data(G_OBJECT(next), "action", GINT_TO_POINTER(1));
    g_object_set_data(G_OBJECT(settings), "action", GINT_TO_POINTER(0));
    gtk_style_context_add_class(gtk_widget_get_style_context(previous), "weather-title");
    gtk_style_context_add_class(gtk_widget_get_style_context(next), "weather-title");
    gtk_style_context_add_class(gtk_widget_get_style_context(settings), "weather-title");
    {
        GtkWidget *large[] = { previous, next, settings };
        guint i;
        for (i = 0; i < G_N_ELEMENTS(large); i++)
        {
            GtkWidget *child = gtk_bin_get_child(GTK_BIN(large[i]));
            if (GTK_IS_LABEL(child))
                set_label_points(child, 24);
        }
    }
    g_object_set_data(G_OBJECT(applet->update_link), "action", GINT_TO_POINTER(2));
    applet->prev_button = previous;
    applet->next_button = next;
    applet->settings_button = settings;
    g_signal_connect(menu, "button-press-event",
                     G_CALLBACK(menu_button_event), applet);
    g_signal_connect(menu, "button-release-event",
                     G_CALLBACK(menu_button_event), applet);
    gtk_button_set_relief(GTK_BUTTON(previous), GTK_RELIEF_NONE);
    gtk_button_set_relief(GTK_BUTTON(next), GTK_RELIEF_NONE);
    gtk_button_set_relief(GTK_BUTTON(settings), GTK_RELIEF_NONE);

    applet->place_name = make_label(english ? "Loading location …" : "Lade Ort …",
                                    "weather-title");
    gtk_widget_set_hexpand(applet->place_name, TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(applet->place_name), PANGO_ELLIPSIZE_END);
    set_label_points(applet->place_name, 24);
    gtk_label_set_max_width_chars(GTK_LABEL(applet->place_name), 28);
    gtk_box_pack_start(GTK_BOX(header), previous, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(header), applet->place_name, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(header), next, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(header), settings, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(outer), header, FALSE, FALSE, 0);

    applet->current_image = make_icon("weather-few-clouds", 78);
    gtk_box_pack_start(GTK_BOX(icon_box), applet->current_image, FALSE, FALSE, 0);
    applet->temperature = make_label("--", "weather-temperature");
    applet->summary = make_label(english ? "Loading weather" :
                                 "Wetterdaten werden geladen", "weather-summary");
    gtk_label_set_line_wrap(GTK_LABEL(applet->summary), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(applet->summary), 22);
    applet->details = make_label("", "weather-small");
    gtk_label_set_line_wrap(GTK_LABEL(applet->details), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(applet->details), 38);
    gtk_box_pack_start(GTK_BOX(current_text), applet->summary, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(current_text), applet->details, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(current), icon_box, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(current), applet->temperature, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(current), current_text, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(outer), current, FALSE, FALSE, 0);

    applet->warning = make_label("", "weather-warning");
    gtk_label_set_line_wrap(GTK_LABEL(applet->warning), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(applet->warning), 38);
    gtk_widget_set_halign(applet->warning, GTK_ALIGN_START);
    applet->status = make_label(english ? "Loading weather data …" :
                                "Lade Wetterdaten …", "weather-small");
    gtk_label_set_line_wrap(GTK_LABEL(applet->status), TRUE);
    gtk_widget_set_halign(applet->status, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(outer), applet->status, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(outer), applet->update_link, FALSE, FALSE, 0);

    add_separator(outer);
    applet->hours_title = make_label(english ? "Next hours" : "Nächste Stunden",
                                     "weather-day");
    gtk_box_pack_start(GTK_BOX(outer), applet->hours_title, FALSE, FALSE, 0);
    applet->hours_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 7);
    gtk_box_set_homogeneous(GTK_BOX(applet->hours_box), TRUE);
    gtk_box_pack_start(GTK_BOX(outer), applet->hours_box, FALSE, FALSE, 0);

    applet->info = make_label(english ? "Sunrise · UV · Rain" :
                              "Sonnenzeiten · UV · Regen", "weather-small");
    gtk_label_set_line_wrap(GTK_LABEL(applet->info), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(applet->info), 42);
    gtk_widget_set_halign(applet->info, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(outer), applet->info, FALSE, FALSE, 2);
    applet->extras = make_label("", "weather-small");
    gtk_label_set_line_wrap(GTK_LABEL(applet->extras), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(applet->extras), 42);
    gtk_widget_set_halign(applet->extras, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(outer), applet->extras, FALSE, FALSE, 2);
    add_separator(outer);
    applet->days_title = make_label(english ? "7-day forecast" :
                                    "7-Tage-Vorschau", "weather-day");
    gtk_box_pack_start(GTK_BOX(outer), applet->days_title, FALSE, FALSE, 0);
    applet->days_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    for (guint i = 0; i < G_N_ELEMENTS(applet->day_columns); i++)
        applet->day_columns[i] = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
    gtk_box_pack_start(GTK_BOX(outer), applet->days_box, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(outer), applet->warning, FALSE, FALSE, 0);

    applet->source = make_label("Wetterdaten: Open-Meteo.com", "weather-source");
    gtk_widget_set_halign(applet->source, GTK_ALIGN_END);
    gtk_box_pack_start(GTK_BOX(footer), applet->source, FALSE, FALSE, 0);
    version = make_label(NULL, "weather-source");
    gtk_label_set_markup(GTK_LABEL(version),
                         "TuxWetter " APP_VERSION
                         " for from TuxWetter KDE Widget from "
                         "<a href=\"" ORIGINAL_RELEASES_URL "\">Mastertac</a>");
    applet->version_label = version;
    gtk_widget_set_halign(version, GTK_ALIGN_START);
    gtk_widget_set_margin_top(version, 8);
    gtk_label_set_line_wrap(GTK_LABEL(version), TRUE);
    gtk_box_pack_start(GTK_BOX(footer), version, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(outer), footer, FALSE, FALSE, 0);
    apply_theme(applet);
    return menu;
}

static void
search_context_free(gpointer data)
{
    SearchContext *context = data;
    g_object_unref(context->applet->plugin);
    g_object_unref(context->results);
    g_object_unref(context->status);
    g_object_unref(context->message);
    g_free(context);
}

static void
search_loaded(GObject *source,
              GAsyncResult *result,
              gpointer user_data)
{
    SearchContext *context = user_data;
    GError *error = NULL;
    GBytes *bytes = soup_session_send_and_read_finish(SOUP_SESSION(source),
                                                       result, &error);
    JsonParser *parser;
    JsonObject *root;
    JsonArray *places;
    gsize length;
    const gchar *body;
    guint i;

    if (!bytes)
    {
        gtk_label_set_text(GTK_LABEL(context->status), error->message);
        g_clear_error(&error);
        search_context_free(context);
        return;
    }
    if (soup_message_get_status(context->message) >= 400)
    {
        gchar *message = g_strdup_printf("Ortssuche antwortet mit HTTP %u",
                                         soup_message_get_status(context->message));
        gtk_label_set_text(GTK_LABEL(context->status), message);
        g_free(message);
        g_bytes_unref(bytes);
        search_context_free(context);
        return;
    }
    body = g_bytes_get_data(bytes, &length);
    parser = json_parser_new();
    if (!json_parser_load_from_data(parser, body, (gssize) length, &error))
    {
        gtk_label_set_text(GTK_LABEL(context->status), error->message);
        g_clear_error(&error);
        g_object_unref(parser);
        g_bytes_unref(bytes);
        search_context_free(context);
        return;
    }
    if (!JSON_NODE_HOLDS_OBJECT(json_parser_get_root(parser)))
    {
        gtk_label_set_text(GTK_LABEL(context->status),
                           "Die Ortssuche lieferte eine ungültige Antwort.");
        g_object_unref(parser);
        g_bytes_unref(bytes);
        search_context_free(context);
        return;
    }
    root = json_node_get_object(json_parser_get_root(parser));
    places = json_object_get_array_member(root, "results");
    if (places)
    {
        for (i = 0; i < json_array_get_length(places); i++)
        {
            JsonObject *item = json_array_get_object_element(places, i);
            const gchar *name = item ? json_string(item, "name") : NULL;
            const gchar *country = item ? json_string(item, "country") : NULL;
            const gchar *admin = item ? json_string(item, "admin1") : NULL;
            gdouble lat;
            gdouble lon;
            gchar *display;
            GtkWidget *row;
            GtkWidget *label;
            Place *place;

            if (!name || !item)
                continue;
            lat = json_number(item, "latitude", NAN);
            lon = json_number(item, "longitude", NAN);
            if (!isfinite(lat) || !isfinite(lon))
                continue;
            display = admin && *admin
                ? g_strdup_printf("%s, %s, %s", name, admin, country ? country : "")
                : g_strdup_printf("%s, %s", name, country ? country : "");
            row = gtk_list_box_row_new();
            label = gtk_label_new(display);
            gtk_widget_set_halign(label, GTK_ALIGN_START);
            gtk_container_add(GTK_CONTAINER(row), label);
            place = place_new(name, lat, lon);
            g_object_set_data_full(G_OBJECT(row), "tux-place", place, place_free);
            gtk_container_add(GTK_CONTAINER(context->results), row);
            g_free(display);
        }
    }
    if (!places || json_array_get_length(places) == 0)
        gtk_label_set_text(GTK_LABEL(context->status), "Keine Orte gefunden.");
    else
        gtk_label_set_text(GTK_LABEL(context->status),
                           "Ort auswählen und „Hinzufügen“ anklicken.");
    gtk_widget_show_all(context->results);
    g_object_unref(parser);
    g_bytes_unref(bytes);
    search_context_free(context);
}

static void
search_places(GtkButton *button,
              gpointer user_data)
{
    WeatherApplet *applet = user_data;
    GtkWidget *entry = g_object_get_data(G_OBJECT(button), "entry");
    GtkWidget *results = g_object_get_data(G_OBJECT(button), "results");
    GtkWidget *status = g_object_get_data(G_OBJECT(button), "status");
    const gchar *query = gtk_entry_get_text(GTK_ENTRY(entry));
    gchar *escaped;
    gchar *url;
    SoupMessage *message;
    SearchContext *context;

    if (!*query)
    {
        gtk_label_set_text(GTK_LABEL(status), "Bitte einen Ort eingeben.");
        return;
    }
    clear_box(results);
    gtk_label_set_text(GTK_LABEL(status), "Suche läuft …");
    escaped = g_uri_escape_string(query, NULL, TRUE);
    url = g_strdup_printf("https://geocoding-api.open-meteo.com/v1/search?"
                          "name=%s&count=10&language=de&format=json", escaped);
    g_free(escaped);
    message = soup_message_new("GET", url);
    g_free(url);
    if (!message)
    {
        gtk_label_set_text(GTK_LABEL(status), "Ortssuche konnte nicht gestartet werden.");
        return;
    }
    soup_message_headers_append(soup_message_get_request_headers(message),
                                "User-Agent", APP_USER_AGENT);
    context = g_new0(SearchContext, 1);
    context->applet = applet;
    context->results = g_object_ref(results);
    context->status = g_object_ref(status);
    context->message = g_object_ref(message);
    g_object_ref(applet->plugin);
    soup_session_send_and_read_async(applet->session, message,
                                     G_PRIORITY_DEFAULT, NULL,
                                     search_loaded, context);
    g_object_unref(message);
}

static void
populate_saved_places(WeatherApplet *applet,
                     GtkComboBoxText *combo)
{
    guint i;

    gtk_combo_box_text_remove_all(combo);
    for (i = 0; i < applet->places->len; i++)
    {
        Place *place = g_ptr_array_index(applet->places, i);
        gtk_combo_box_text_append_text(combo, place->name);
    }
    if (applet->places->len > 0)
        gtk_combo_box_set_active(GTK_COMBO_BOX(combo),
                                 (gint) applet->place_index);
}

static void
add_selected_place(GtkButton *button,
                   gpointer user_data)
{
    WeatherApplet *applet = user_data;
    GtkWidget *results = g_object_get_data(G_OBJECT(button), "results");
    GtkWidget *status = g_object_get_data(G_OBJECT(button), "status");
    GtkWidget *saved_places = g_object_get_data(G_OBJECT(button),
                                                "saved-places");
    GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(results));
    Place *selected;
    guint i;

    if (!row)
    {
        gtk_label_set_text(GTK_LABEL(status), "Bitte zuerst einen Treffer auswählen.");
        return;
    }
    selected = g_object_get_data(G_OBJECT(row), "tux-place");
    if (!selected)
    {
        gtk_label_set_text(GTK_LABEL(status), "Der ausgewählte Ort ist ungültig.");
        return;
    }
    applet->auto_location = FALSE;
    for (i = 0; i < applet->places->len; i++)
    {
        Place *place = g_ptr_array_index(applet->places, i);
        if (fabs(place->latitude - selected->latitude) < 0.001 &&
            fabs(place->longitude - selected->longitude) < 0.001)
        {
            applet->place_index = i;
            populate_saved_places(applet, GTK_COMBO_BOX_TEXT(saved_places));
            save_settings(applet);
            clear_weather_for_place_change(applet);
            fetch_weather(applet);
            gtk_label_set_text(GTK_LABEL(status), "Dieser Ort ist bereits gespeichert.");
            return;
        }
    }
    g_ptr_array_add(applet->places,
                    place_new(selected->name, selected->latitude,
                              selected->longitude));
    applet->place_index = applet->places->len - 1;
    populate_saved_places(applet, GTK_COMBO_BOX_TEXT(saved_places));
    save_settings(applet);
    clear_weather_for_place_change(applet);
    fetch_weather(applet);
    gtk_label_set_text(GTK_LABEL(status), "Ort gespeichert.");
}

static void
remove_place(GtkButton *button,
             gpointer user_data)
{
    WeatherApplet *applet = user_data;
    GtkWidget *saved_places = g_object_get_data(G_OBJECT(button),
                                                "saved-places");
    GtkWidget *status = g_object_get_data(G_OBJECT(button), "status");
    gint remove_index = saved_places
        ? gtk_combo_box_get_active(GTK_COMBO_BOX(saved_places))
        : (gint) applet->place_index;

    if (applet->places->len <= 1)
    {
        if (status)
            gtk_label_set_text(GTK_LABEL(status),
                               "Mindestens ein Ort muss gespeichert bleiben.");
        return;
    }
    if (remove_index < 0 || (guint) remove_index >= applet->places->len)
        return;
    g_ptr_array_remove_index(applet->places, (guint) remove_index);
    if (applet->place_index > (guint) remove_index)
        applet->place_index--;
    else if (applet->place_index == (guint) remove_index)
        applet->place_index %= applet->places->len;
    if (saved_places)
        populate_saved_places(applet, GTK_COMBO_BOX_TEXT(saved_places));
    save_settings(applet);
    clear_weather_for_place_change(applet);
    fetch_weather(applet);
    if (status)
        gtk_label_set_text(GTK_LABEL(status), "Ort entfernt.");
}

static gboolean
import_settings_file(WeatherApplet *applet,
                     const gchar *path,
                     GError **error)
{
    GKeyFile *imported = g_key_file_new();
    gchar **saved_places;
    gsize n_places = 0;
    GPtrArray *places = g_ptr_array_new_with_free_func(place_free);
    Place *auto_place = NULL;
    gint saved_index = 0;
    guint i;

    if (!g_key_file_load_from_file(imported, path, G_KEY_FILE_NONE, error))
        goto failed;
    if (!g_key_file_has_group(imported, "display") ||
        !g_key_file_has_group(imported, "location") ||
        !g_key_file_has_key(imported, "location", PLACES_KEY, NULL))
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "Die Datei ist keine TuX-Wetter-Sicherung.");
        goto failed;
    }
    saved_places = g_key_file_get_string_list(imported, "location",
                                               PLACES_KEY, &n_places, error);
    if (!saved_places)
        goto failed;
    for (i = 0; i < n_places; i++)
    {
        gchar **fields = g_strsplit(saved_places[i], "|", 3);
        gchar *name = fields[0] ? g_uri_unescape_string(fields[0], NULL) : NULL;
        gchar *end_lat = NULL;
        gchar *end_lon = NULL;
        gdouble lat = fields[1] ? g_ascii_strtod(fields[1], &end_lat) : NAN;
        gdouble lon = fields[2] ? g_ascii_strtod(fields[2], &end_lon) : NAN;
        if (name && end_lat != fields[1] && *end_lat == '\0' &&
            end_lon != fields[2] && *end_lon == '\0' &&
            isfinite(lat) && isfinite(lon) &&
            lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180)
            g_ptr_array_add(places, place_new(name, lat, lon));
        g_free(name);
        g_strfreev(fields);
    }
    g_strfreev(saved_places);
    if (places->len == 0)
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "Die Sicherung enthält keinen gültigen Ort.");
        goto failed;
    }

    saved_index = g_key_file_get_integer(imported, "location",
                                         "active-place-index", NULL);
    applet->place_index = saved_index >= 0 &&
        (guint) saved_index < places->len ? (guint) saved_index : 0;
    if (g_key_file_has_key(imported, "display", "fahrenheit", NULL))
        applet->fahrenheit = g_key_file_get_boolean(imported, "display",
                                                    "fahrenheit", NULL);
    if (g_key_file_has_key(imported, "display", "refresh-minutes", NULL))
    {
        gint refresh = g_key_file_get_integer(imported, "display",
                                              "refresh-minutes", NULL);
        if (refresh >= 10 && refresh <= 180)
            applet->refresh_minutes = (guint) refresh;
    }
    if (g_key_file_has_key(imported, "display", "forecast-days", NULL))
    {
        gint days = g_key_file_get_integer(imported, "display", "forecast-days", NULL);
        if (days >= 5 && days <= 10)
            applet->forecast_days = (guint) days;
        else
            g_warning("%s: invalid imported forecast-days setting: %d", APP_NAME, days);
    }
    if (g_key_file_has_key(imported, "display", "theme", NULL))
    {
        gchar *theme = g_key_file_get_string(imported, "display",
                                              "theme", NULL);
        if (theme && *theme)
        {
            g_free(applet->theme);
            applet->theme = theme;
        }
        else
            g_free(theme);
    }
    if (g_key_file_has_key(imported, "provider", "weather-source", NULL))
    {
        gchar *provider = g_key_file_get_string(imported, "provider",
                                                "weather-source", NULL);
        if (g_strcmp0(provider, "openmeteo") == 0 ||
            g_strcmp0(provider, "metno") == 0 ||
            g_strcmp0(provider, "dwd") == 0)
        {
            g_free(applet->provider);
            applet->provider = g_strdup(provider);
        }
        g_free(provider);
    }
    if (g_key_file_has_key(imported, "display", "language", NULL))
    {
        gchar *language = g_key_file_get_string(imported, "display",
                                                "language", NULL);
        if (g_strcmp0(language, "auto") == 0 ||
            g_strcmp0(language, "de") == 0 ||
            g_strcmp0(language, "en") == 0)
        {
            g_free(applet->language);
            applet->language = language;
        }
        else
            g_free(language);
    }
#define IMPORT_BOOLEAN(group, key, field) \
    G_STMT_START { \
        if (g_key_file_has_key(imported, group, key, NULL)) \
            applet->field = g_key_file_get_boolean(imported, group, key, NULL); \
    } G_STMT_END
    IMPORT_BOOLEAN("display", "show-panel-icon", show_panel_icon);
    IMPORT_BOOLEAN("display", "show-panel-temperature", show_panel_temperature);
    IMPORT_BOOLEAN("display", "show-details", show_details);
    IMPORT_BOOLEAN("display", "show-forecast", show_forecast);
    IMPORT_BOOLEAN("display", "show-air-quality", show_air_quality);
    IMPORT_BOOLEAN("display", "show-moon", show_moon);
    IMPORT_BOOLEAN("display", "show-measured", show_measured);
    IMPORT_BOOLEAN("display", "animations", animations);
    IMPORT_BOOLEAN("location", "auto-enabled", auto_location);
    IMPORT_BOOLEAN("alerts", "enabled", warnings_enabled);
    IMPORT_BOOLEAN("alerts", "notifications", notifications_enabled);
#undef IMPORT_BOOLEAN
    if (g_key_file_has_key(imported, "alerts", "minimum-level", NULL))
        applet->notification_level = (guint) CLAMP(
            g_key_file_get_integer(imported, "alerts", "minimum-level", NULL),
            1, 4);
    if (g_key_file_has_key(imported, "location", "auto-name", NULL) &&
        g_key_file_has_key(imported, "location", "auto-latitude", NULL) &&
        g_key_file_has_key(imported, "location", "auto-longitude", NULL))
    {
        gchar *name = g_key_file_get_string(imported, "location",
                                             "auto-name", NULL);
        gdouble lat = g_key_file_get_double(imported, "location",
                                             "auto-latitude", NULL);
        gdouble lon = g_key_file_get_double(imported, "location",
                                             "auto-longitude", NULL);
        if (name && isfinite(lat) && isfinite(lon) &&
            lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180)
            auto_place = place_new(name, lat, lon);
        g_free(name);
    }
    g_ptr_array_unref(applet->places);
    applet->places = places;
    place_free(applet->auto_place);
    applet->auto_place = auto_place;
    g_key_file_unref(applet->settings);
    applet->settings = imported;
    save_settings(applet);
    apply_theme(applet);
    apply_display_options(applet);
    set_animation_state(applet);
    if (applet->refresh_source)
        g_source_remove(applet->refresh_source);
    applet->refresh_source = g_timeout_add_seconds(
        applet->refresh_minutes * 60, refresh_timeout, applet);
    clear_weather_for_place_change(applet);
    if (applet->auto_location)
        fetch_auto_location(applet);
    else
        fetch_weather(applet);
    return TRUE;

failed:
    g_ptr_array_unref(places);
    g_key_file_unref(imported);
    return FALSE;
}

static void
export_settings_clicked(GtkButton *button,
                        gpointer user_data)
{
    GtkWidget *dialog = GTK_WIDGET(user_data);
    WeatherApplet *applet = g_object_get_data(G_OBJECT(dialog), "applet");
    GtkWidget *chooser = gtk_file_chooser_dialog_new(
        "TuX-Wetter-Einstellungen sichern", GTK_WINDOW(dialog),
        GTK_FILE_CHOOSER_ACTION_SAVE, "Abbrechen", GTK_RESPONSE_CANCEL,
        "Sichern", GTK_RESPONSE_ACCEPT, NULL);
    GtkWidget *status = g_object_get_data(G_OBJECT(dialog), "status");
    gint response;

    (void) button;
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(chooser),
                                     "tux-wetter-settings.ini");
    response = gtk_dialog_run(GTK_DIALOG(chooser));
    if (response == GTK_RESPONSE_ACCEPT)
    {
        gchar *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(chooser));
        gsize length;
        GError *error = NULL;
        gchar *data = g_key_file_to_data(applet->settings, &length, &error);
        if (data && g_file_set_contents(path, data, (gssize) length, &error))
            gtk_label_set_text(GTK_LABEL(status),
                               "Einstellungen wurden gesichert.");
        else
        {
            gtk_label_set_text(GTK_LABEL(status), error
                               ? error->message : "Export fehlgeschlagen.");
            g_warning("%s: settings export failed: %s", APP_NAME,
                      error ? error->message : "unable to serialize settings");
        }
        g_clear_error(&error);
        g_free(data);
        g_free(path);
    }
    gtk_widget_destroy(chooser);
}

static void
import_settings_clicked(GtkButton *button,
                        gpointer user_data)
{
    GtkWidget *dialog = GTK_WIDGET(user_data);
    WeatherApplet *applet = g_object_get_data(G_OBJECT(dialog), "applet");
    GtkWidget *status = g_object_get_data(G_OBJECT(dialog), "status");
    GtkWidget *chooser = gtk_file_chooser_dialog_new(
        "TuX-Wetter-Einstellungen laden", GTK_WINDOW(dialog),
        GTK_FILE_CHOOSER_ACTION_OPEN, "Abbrechen", GTK_RESPONSE_CANCEL,
        "Laden", GTK_RESPONSE_ACCEPT, NULL);
    gint response;

    (void) button;
    response = gtk_dialog_run(GTK_DIALOG(chooser));
    if (response == GTK_RESPONSE_ACCEPT)
    {
        gchar *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(chooser));
        GError *error = NULL;
        if (import_settings_file(applet, path, &error))
        {
            gtk_widget_destroy(chooser);
            gtk_widget_destroy(dialog);
            gtk_label_set_text(GTK_LABEL(applet->status),
                               "Einstellungen importiert.");
            gtk_widget_show(applet->status);
            g_free(path);
            return;
        }
        gtk_label_set_text(GTK_LABEL(status), error
                           ? error->message : "Import fehlgeschlagen.");
        g_warning("%s: settings import failed: %s", APP_NAME,
                  error ? error->message : "invalid settings file");
        g_clear_error(&error);
        g_free(path);
    }
    gtk_widget_destroy(chooser);
}

static void
preferences_response(GtkDialog *dialog,
                     gint response,
                     gpointer user_data)
{
    WeatherApplet *applet = user_data;
    GtkWidget *unit = g_object_get_data(G_OBJECT(dialog), "unit");
    GtkWidget *theme = g_object_get_data(G_OBJECT(dialog), "theme");
    GtkWidget *refresh = g_object_get_data(G_OBJECT(dialog), "refresh");
    GtkWidget *panel_icon = g_object_get_data(G_OBJECT(dialog), "panel-icon");
    GtkWidget *panel_temperature = g_object_get_data(G_OBJECT(dialog),
                                                     "panel-temperature");
    GtkWidget *details = g_object_get_data(G_OBJECT(dialog), "details");
    GtkWidget *forecast = g_object_get_data(G_OBJECT(dialog), "forecast");
    GtkWidget *forecast_days = g_object_get_data(G_OBJECT(dialog), "forecast-days");
    GtkWidget *saved_places = g_object_get_data(G_OBJECT(dialog),
                                                "saved-places");
    GtkWidget *provider = g_object_get_data(G_OBJECT(dialog), "provider");
    GtkWidget *air_quality = g_object_get_data(G_OBJECT(dialog), "air-quality");
    GtkWidget *moon = g_object_get_data(G_OBJECT(dialog), "moon");
    GtkWidget *measured = g_object_get_data(G_OBJECT(dialog), "measured");
    GtkWidget *auto_location = g_object_get_data(G_OBJECT(dialog), "auto-location");
    GtkWidget *warnings = g_object_get_data(G_OBJECT(dialog), "warnings");
    GtkWidget *notifications = g_object_get_data(G_OBJECT(dialog), "notifications");
    GtkWidget *notify_level = g_object_get_data(G_OBJECT(dialog), "notify-level");
    GtkWidget *language = g_object_get_data(G_OBJECT(dialog), "language");
    GtkWidget *animations = g_object_get_data(G_OBJECT(dialog), "animations");
    GtkWidget *status = g_object_get_data(G_OBJECT(dialog), "status");

    if (response != GTK_RESPONSE_CANCEL)
    {
        gchar *selected_theme;
        applet->fahrenheit = gtk_combo_box_get_active(GTK_COMBO_BOX(unit)) == 1;
        applet->refresh_minutes = (guint) gtk_spin_button_get_value_as_int(
            GTK_SPIN_BUTTON(refresh));
        applet->show_panel_icon =
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(panel_icon));
        applet->show_panel_temperature =
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(panel_temperature));
        applet->show_details =
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(details));
        applet->show_forecast =
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(forecast));
        applet->forecast_days = (guint) gtk_spin_button_get_value_as_int(
            GTK_SPIN_BUTTON(forecast_days));
        applet->show_air_quality =
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(air_quality));
        applet->show_moon =
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(moon));
        applet->show_measured =
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(measured));
        applet->animations =
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(animations));
        applet->auto_location =
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(auto_location));
        applet->warnings_enabled =
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(warnings));
        applet->notifications_enabled =
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(notifications));
        applet->notification_level = (guint) gtk_spin_button_get_value_as_int(
            GTK_SPIN_BUTTON(notify_level));
        {
            gchar *selected_language = g_strdup(gtk_combo_box_get_active_id(
                GTK_COMBO_BOX(language)));
            if (selected_language)
            {
                g_free(applet->language);
                applet->language = selected_language;
            }
        }
        set_provider_from_combo(applet, GTK_COMBO_BOX(provider));
        if (gtk_combo_box_get_active(GTK_COMBO_BOX(saved_places)) >= 0)
            applet->place_index = (guint) gtk_combo_box_get_active(
                GTK_COMBO_BOX(saved_places));
        selected_theme = gtk_combo_box_text_get_active_text(
            GTK_COMBO_BOX_TEXT(theme));
        g_free(applet->theme);
        applet->theme = selected_theme;
        if (!applet->theme)
            applet->theme = g_strdup("violett");
        apply_theme(applet);
        apply_display_options(applet);
        set_animation_state(applet);
        save_settings(applet);
        update_display(applet);
        if (applet->refresh_source)
            g_source_remove(applet->refresh_source);
        applet->refresh_source = g_timeout_add_seconds(
            applet->refresh_minutes * 60, refresh_timeout, applet);
        if (applet->auto_location)
            fetch_auto_location(applet);
        else
            fetch_weather(applet);
    }
    (void) status;
    gtk_widget_destroy(GTK_WIDGET(dialog));
}

static void
show_preferences(WeatherApplet *applet)
{
    GtkWidget *dialog;
    GtkWidget *content;
    GtkWidget *grid;
    GtkWidget *entry;
    GtkWidget *search;
    GtkWidget *results;
    GtkWidget *scroll;
    GtkWidget *status;
    GtkWidget *add;
    GtkWidget *remove;
    GtkWidget *unit;
    GtkWidget *theme;
    GtkWidget *refresh;
    GtkWidget *label;
    GtkWidget *search_row;
    GtkWidget *place_section;
    GtkWidget *panel_icon;
    GtkWidget *panel_temperature;
    GtkWidget *details;
    GtkWidget *forecast;
    GtkWidget *forecast_days;
    GtkWidget *saved_places;
    GtkWidget *provider;
    GtkWidget *air_quality;
    GtkWidget *moon;
    GtkWidget *measured;
    GtkWidget *auto_location;
    GtkWidget *warnings;
    GtkWidget *notifications;
    GtkWidget *notify_level;
    GtkWidget *prefs_scroll;
    GtkWidget *language;
    GtkWidget *animations;
    GtkWidget *export_settings;
    GtkWidget *import_settings;
    gint unit_index;
    gint theme_index = 0;
    guint i;
    static const gchar *themes[] = {
        "violett", "blau", "petrol", "gruen", "bordeaux",
        "sonnenuntergang", "graphit", "nacht"
    };

    dialog = gtk_dialog_new_with_buttons("TuX-Wetter einrichten",
                                         GTK_WINDOW(gtk_widget_get_toplevel(
                                             GTK_WIDGET(applet->plugin))),
                                         GTK_DIALOG_DESTROY_WITH_PARENT,
                                         "Schließen", GTK_RESPONSE_CLOSE,
                                         "Speichern und schließen", GTK_RESPONSE_OK,
                                         NULL);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 600, 900);
    content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    prefs_scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(prefs_scroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_box_pack_start(GTK_BOX(content), prefs_scroll, TRUE, TRUE, 0);
    grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 14);
    gtk_container_add(GTK_CONTAINER(prefs_scroll), grid);

    place_section = make_label("Ort suchen und speichern", "heading");
    gtk_widget_set_halign(place_section, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), place_section, 0, 0, 3, 1);
    entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "Ort oder Postleitzahl");
    search = gtk_button_new_with_label("Suchen");
    search_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_pack_start(GTK_BOX(search_row), entry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(search_row), search, FALSE, FALSE, 0);
    gtk_grid_attach(GTK_GRID(grid), search_row, 0, 1, 3, 1);

    results = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(results), GTK_SELECTION_SINGLE);
    scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(scroll, -1, 130);
    gtk_container_add(GTK_CONTAINER(scroll), results);
    gtk_grid_attach(GTK_GRID(grid), scroll, 0, 2, 3, 1);

    status = gtk_label_new("Die Ortsdaten werden an Open-Meteo gesendet.");
    gtk_widget_set_halign(status, GTK_ALIGN_START);
    gtk_label_set_line_wrap(GTK_LABEL(status), TRUE);
    gtk_grid_attach(GTK_GRID(grid), status, 0, 3, 3, 1);
    label = make_label("Gespeicherte Orte", NULL);
    gtk_grid_attach(GTK_GRID(grid), label, 0, 4, 3, 1);
    saved_places = gtk_combo_box_text_new();
    populate_saved_places(applet, GTK_COMBO_BOX_TEXT(saved_places));
    gtk_grid_attach(GTK_GRID(grid), saved_places, 0, 5, 3, 1);
    add = gtk_button_new_with_label("Ausgewählten Ort hinzufügen");
    remove = gtk_button_new_with_label("Ausgewählten Ort entfernen");
    gtk_grid_attach(GTK_GRID(grid), add, 0, 6, 2, 1);
    gtk_grid_attach(GTK_GRID(grid), remove, 2, 6, 1, 1);

    label = make_label("Einheit", NULL);
    gtk_grid_attach(GTK_GRID(grid), label, 0, 7, 1, 1);
    unit = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(unit), "Celsius");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(unit), "Fahrenheit");
    unit_index = applet->fahrenheit ? 1 : 0;
    gtk_combo_box_set_active(GTK_COMBO_BOX(unit), unit_index);
    gtk_grid_attach(GTK_GRID(grid), unit, 1, 7, 2, 1);

    label = make_label("Farbschema", NULL);
    gtk_grid_attach(GTK_GRID(grid), label, 0, 8, 1, 1);
    theme = gtk_combo_box_text_new();
    for (i = 0; i < G_N_ELEMENTS(themes); i++)
    {
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(theme), themes[i]);
        if (g_strcmp0(applet->theme, themes[i]) == 0)
            theme_index = (gint) i;
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(theme), theme_index);
    gtk_grid_attach(GTK_GRID(grid), theme, 1, 8, 2, 1);

    label = make_label("Aktualisierung (Minuten)", NULL);
    gtk_grid_attach(GTK_GRID(grid), label, 0, 9, 1, 1);
    refresh = gtk_spin_button_new_with_range(10, 180, 5);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(refresh),
                              applet->refresh_minutes);
    gtk_grid_attach(GTK_GRID(grid), refresh, 1, 9, 2, 1);

    label = make_label("Panelanzeige und Wetterdetails", "heading");
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), label, 0, 10, 3, 1);
    panel_icon = gtk_check_button_new_with_label("Wetter-Symbol im Panel");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(panel_icon),
                                 applet->show_panel_icon);
    gtk_grid_attach(GTK_GRID(grid), panel_icon, 0, 11, 3, 1);
    panel_temperature = gtk_check_button_new_with_label(
        "Temperatur im Panel");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(panel_temperature),
                                 applet->show_panel_temperature);
    gtk_grid_attach(GTK_GRID(grid), panel_temperature, 0, 12, 3, 1);
    details = gtk_check_button_new_with_label(
        "Wetterdetails (Wind, Luftfeuchte, UV und Niederschlag)");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(details),
                                 applet->show_details);
    gtk_grid_attach(GTK_GRID(grid), details, 0, 13, 3, 1);
    forecast = gtk_check_button_new_with_label(
        "Stunden- und Tagesvorschau anzeigen");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(forecast),
                                 applet->show_forecast);
    gtk_grid_attach(GTK_GRID(grid), forecast, 0, 14, 3, 1);
    {
        GtkWidget *days_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        label = make_label(use_english(applet) ? "Forecast days (5–10)" :
                           "Vorschautage (5–10)", NULL);
        forecast_days = gtk_spin_button_new_with_range(5, 10, 1);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(forecast_days), applet->forecast_days);
        gtk_box_pack_start(GTK_BOX(days_row), label, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(days_row), forecast_days, FALSE, FALSE, 0);
        gtk_grid_attach(GTK_GRID(grid), days_row, 0, 31, 3, 1);
    }
    label = make_label("Wetteranbieter für aktuelle Messwerte", NULL);
    gtk_grid_attach(GTK_GRID(grid), label, 0, 15, 1, 1);
    provider = provider_combo_new(applet->provider);
    gtk_grid_attach(GTK_GRID(grid), provider, 1, 15, 2, 1);
    label = make_label("Open-Meteo liefert weiterhin Vorhersage, UV und Sonnenzeiten.", "weather-small");
    gtk_grid_attach(GTK_GRID(grid), label, 0, 16, 3, 1);
    air_quality = gtk_check_button_new_with_label(
        "Luftqualität sowie Birken-/Gräserpollen");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(air_quality),
                                 applet->show_air_quality);
    gtk_grid_attach(GTK_GRID(grid), air_quality, 0, 17, 3, 1);
    moon = gtk_check_button_new_with_label(
        "Mondphase und Mondauf/-untergang");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(moon), applet->show_moon);
    gtk_grid_attach(GTK_GRID(grid), moon, 0, 18, 3, 1);
    measured = gtk_check_button_new_with_label(
        "DWD-Messstationswert anzeigen (bei DWD-Anbieter)");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(measured),
                                 applet->show_measured);
    gtk_grid_attach(GTK_GRID(grid), measured, 0, 19, 3, 1);
    auto_location = gtk_check_button_new_with_label(
        "Standort automatisch über GeoJS bestimmen (sendet IP-Standortdaten)");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(auto_location),
                                 applet->auto_location);
    gtk_grid_attach(GTK_GRID(grid), auto_location, 0, 20, 3, 1);
    warnings = gtk_check_button_new_with_label(
        "Amtliche Wetterwarnungen für den Standort anzeigen (CH/AT/DE)");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(warnings),
                                 applet->warnings_enabled);
    gtk_grid_attach(GTK_GRID(grid), warnings, 0, 21, 3, 1);
    notifications = gtk_check_button_new_with_label(
        "Desktop-Benachrichtigungen für Warnungen aktivieren");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(notifications),
                                 applet->notifications_enabled);
    gtk_grid_attach(GTK_GRID(grid), notifications, 0, 22, 3, 1);
    label = make_label("Mindestwarnstufe für Benachrichtigungen (1–4)", NULL);
    gtk_grid_attach(GTK_GRID(grid), label, 0, 23, 2, 1);
    notify_level = gtk_spin_button_new_with_range(1, 4, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(notify_level),
                              applet->notification_level);
    gtk_grid_attach(GTK_GRID(grid), notify_level, 2, 23, 1, 1);
    label = make_label("Sprache / Sprache des Systems", NULL);
    gtk_grid_attach(GTK_GRID(grid), label, 0, 24, 2, 1);
    language = gtk_combo_box_text_new();
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(language), "auto", "System");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(language), "de", "Deutsch");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(language), "en", "English");
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(language), applet->language);
    gtk_grid_attach(GTK_GRID(grid), language, 2, 24, 1, 1);
    label = make_label("Einstellungen sichern oder laden", "heading");
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), label, 0, 25, 3, 1);
    export_settings = gtk_button_new_with_label("Sicherung exportieren …");
    import_settings = gtk_button_new_with_label("Sicherung importieren …");
    gtk_grid_attach(GTK_GRID(grid), export_settings, 0, 26, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), import_settings, 1, 26, 2, 1);
    animations = gtk_check_button_new_with_label(
        "Sanfte Symbolanimation anzeigen");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(animations),
                                 applet->animations);
    gtk_grid_attach(GTK_GRID(grid), animations, 0, 27, 3, 1);
    {
        GtkWidget *updates = gtk_check_button_new_with_label(
            "Beim Start auf neue Version prüfen (GitHub)");
        GtkWidget *check_now = gtk_button_new_with_label("Jetzt prüfen");
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(updates),
                                     applet->update_check_enabled);
        gtk_grid_attach(GTK_GRID(grid), updates, 0, 28, 2, 1);
        gtk_grid_attach(GTK_GRID(grid), check_now, 2, 28, 1, 1);
        applet->update_status = make_label(applet->update_version ?
            "Update verfügbar" : "", "weather-small");
        gtk_widget_set_halign(applet->update_status, GTK_ALIGN_START);
        gtk_grid_attach(GTK_GRID(grid), applet->update_status, 0, 29, 3, 1);
        {
            GtkWidget *about = gtk_button_new_with_label(
                "Über TuX-Wetter (Version " APP_VERSION ")");
            gtk_grid_attach(GTK_GRID(grid), about, 0, 30, 3, 1);
            g_signal_connect(about, "clicked", G_CALLBACK(about_clicked), applet);
        }
        g_signal_connect(updates, "toggled",
                         G_CALLBACK(update_enabled_toggled), applet);
        g_signal_connect(check_now, "clicked",
                         G_CALLBACK(update_check_now_clicked), applet);
        g_signal_connect(applet->update_status, "destroy",
                         G_CALLBACK(update_status_destroyed), applet);
    }

    gtk_widget_set_halign(status, GTK_ALIGN_START);
    g_object_set_data(G_OBJECT(dialog), "unit", unit);
    g_object_set_data(G_OBJECT(dialog), "theme", theme);
    g_object_set_data(G_OBJECT(dialog), "refresh", refresh);
    g_object_set_data(G_OBJECT(dialog), "panel-icon", panel_icon);
    g_object_set_data(G_OBJECT(dialog), "panel-temperature", panel_temperature);
    g_object_set_data(G_OBJECT(dialog), "details", details);
    g_object_set_data(G_OBJECT(dialog), "forecast", forecast);
    g_object_set_data(G_OBJECT(dialog), "forecast-days", forecast_days);
    g_object_set_data(G_OBJECT(dialog), "saved-places", saved_places);
    g_object_set_data(G_OBJECT(dialog), "provider", provider);
    g_object_set_data(G_OBJECT(dialog), "air-quality", air_quality);
    g_object_set_data(G_OBJECT(dialog), "moon", moon);
    g_object_set_data(G_OBJECT(dialog), "measured", measured);
    g_object_set_data(G_OBJECT(dialog), "auto-location", auto_location);
    g_object_set_data(G_OBJECT(dialog), "warnings", warnings);
    g_object_set_data(G_OBJECT(dialog), "notifications", notifications);
    g_object_set_data(G_OBJECT(dialog), "notify-level", notify_level);
    g_object_set_data(G_OBJECT(dialog), "language", language);
    g_object_set_data(G_OBJECT(dialog), "animations", animations);
    g_object_set_data(G_OBJECT(dialog), "applet", applet);
    g_object_set_data(G_OBJECT(dialog), "status", status);
    g_object_set_data(G_OBJECT(search), "dialog", dialog);
    g_object_set_data(G_OBJECT(search), "entry", entry);
    g_object_set_data(G_OBJECT(search), "results", results);
    g_object_set_data(G_OBJECT(search), "status", status);
    g_object_set_data(G_OBJECT(add), "dialog", dialog);
    g_object_set_data(G_OBJECT(add), "results", results);
    g_object_set_data(G_OBJECT(add), "status", status);
    g_object_set_data(G_OBJECT(add), "saved-places", saved_places);
    g_object_set_data(G_OBJECT(remove), "status", status);
    g_object_set_data(G_OBJECT(remove), "saved-places", saved_places);
    g_signal_connect(search, "clicked", G_CALLBACK(search_places), applet);
    g_signal_connect(add, "clicked", G_CALLBACK(add_selected_place), applet);
    g_signal_connect(remove, "clicked", G_CALLBACK(remove_place), applet);
    g_signal_connect(unit, "changed", G_CALLBACK(preferences_changed), dialog);
    g_signal_connect(theme, "changed", G_CALLBACK(preferences_changed), dialog);
    g_signal_connect(refresh, "value-changed",
                     G_CALLBACK(preferences_changed), dialog);
    g_signal_connect(panel_icon, "toggled",
                     G_CALLBACK(preferences_changed), dialog);
    g_signal_connect(panel_temperature, "toggled",
                     G_CALLBACK(preferences_changed), dialog);
    g_signal_connect(details, "toggled", G_CALLBACK(preferences_changed), dialog);
    g_signal_connect(forecast, "toggled",
                     G_CALLBACK(preferences_changed), dialog);
    g_signal_connect(forecast_days, "value-changed",
                     G_CALLBACK(preferences_changed), dialog);
    g_signal_connect(saved_places, "changed",
                     G_CALLBACK(preferences_changed), dialog);
    g_signal_connect(provider, "changed", G_CALLBACK(preferences_changed),
                     dialog);
    g_signal_connect(air_quality, "toggled",
                     G_CALLBACK(preferences_changed), dialog);
    g_signal_connect(moon, "toggled", G_CALLBACK(preferences_changed), dialog);
    g_signal_connect(measured, "toggled",
                     G_CALLBACK(preferences_changed), dialog);
    g_signal_connect(auto_location, "toggled",
                     G_CALLBACK(preferences_changed), dialog);
    g_signal_connect(warnings, "toggled",
                     G_CALLBACK(preferences_changed), dialog);
    g_signal_connect(notifications, "toggled",
                     G_CALLBACK(preferences_changed), dialog);
    g_signal_connect(notify_level, "value-changed",
                     G_CALLBACK(preferences_changed), dialog);
    g_signal_connect(language, "changed", G_CALLBACK(preferences_changed),
                     dialog);
    g_signal_connect(export_settings, "clicked",
                     G_CALLBACK(export_settings_clicked), dialog);
    g_signal_connect(import_settings, "clicked",
                     G_CALLBACK(import_settings_clicked), dialog);
    g_signal_connect(animations, "toggled",
                     G_CALLBACK(preferences_changed), dialog);
    g_signal_connect(dialog, "response",
                     G_CALLBACK(preferences_response), applet);
    gtk_widget_show_all(dialog);
}

static void
configure_plugin(XfcePanelPlugin *plugin,
                 gpointer user_data)
{
    (void) plugin;
    show_preferences(user_data);
}

static void
show_about(WeatherApplet *applet)
{
    gboolean english = use_english(applet);
    const gchar *authors[] = { "19nkn80 (Xfce 4 port)",
                               "Mastertac (original TuX-Wetter 1.5, KDE Plasma)",
                               NULL };
    gchar *comments = g_strdup(english ?
        "Weather widget for the Xfce 4 panel.\n\n"
        "This is a fork of the \"Tux-Wetter-1-5\" KDE Plasma widget by Mastertac." :
        "Wetter-Widget für das Xfce-4-Panel.\n\n"
        "Dies ist ein Fork des KDE-Plasma-Widgets \"Tux-Wetter-1-5\" "
        "vom Benutzer Mastertac.");

    gtk_menu_popdown(GTK_MENU(applet->popover));
    gtk_show_about_dialog(NULL,
                          "program-name", "TuX-Wetter",
                          "version", APP_VERSION,
                          "comments", comments,
                          "website", "https://github.com/19nkn80/Tux-Wetter-XFCE4",
                          "website-label", "github.com/19nkn80/Tux-Wetter-XFCE4",
                          "authors", authors,
                          "license-type", GTK_LICENSE_GPL_3_0,
                          "logo-icon-name", "weather-few-clouds",
                          NULL);
    g_free(comments);
}

static void
about_plugin(XfcePanelPlugin *plugin,
             gpointer user_data)
{
    (void) plugin;
    show_about(user_data);
}

static void
about_clicked(GtkButton *button,
              gpointer user_data)
{
    (void) button;
    show_about(user_data);
}

static void
orientation_changed(XfcePanelPlugin *plugin,
                   GtkOrientation orientation,
                   gpointer user_data)
{
    WeatherApplet *applet = user_data;
    (void) plugin;
    gtk_orientable_set_orientation(GTK_ORIENTABLE(applet->panel_box),
                                   orientation);
}

static void
applet_free(gpointer data)
{
    WeatherApplet *applet = data;

    for (guint i = 0; i < G_N_ELEMENTS(applet->day_columns); i++)
        g_clear_object(&applet->day_columns[i]);
    if (applet->refresh_source)
        g_source_remove(applet->refresh_source);
    g_clear_object(&applet->session);
    if (applet->settings)
        g_key_file_unref(applet->settings);
    if (applet->places)
        g_ptr_array_unref(applet->places);
    place_free(applet->auto_place);
    weather_data_free(applet->weather);
    g_free(applet->settings_path);
    g_free(applet->theme);
    g_free(applet->provider);
    g_free(applet->language);
    g_free(applet->official_warning);
    g_free(applet->last_notification);
    g_free(applet->update_version);
    g_free(applet->update_tag);
    g_free(applet->notified_tag);
    g_free(applet);
}

static void
construct_plugin(XfcePanelPlugin *plugin)
{
    WeatherApplet *applet = g_new0(WeatherApplet, 1);
    applet->plugin = plugin;
    load_settings(applet);
    applet->session = soup_session_new();
    soup_session_set_timeout(applet->session, 15);
    g_object_set_data_full(G_OBJECT(plugin), "tux-weather-applet",
                           applet, applet_free);

    applet->button = gtk_menu_button_new();
    gtk_widget_set_tooltip_text(applet->button, APP_NAME);
    applet->panel_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
    applet->panel_image = gtk_image_new_from_icon_name("weather-few-clouds",
                                                       GTK_ICON_SIZE_MENU);
    applet->panel_temperature = gtk_label_new("--");
    gtk_box_pack_start(GTK_BOX(applet->panel_box), applet->panel_image, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(applet->panel_box), applet->panel_temperature, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(applet->button), applet->panel_box);
    gtk_container_add(GTK_CONTAINER(plugin), applet->button);
    xfce_panel_plugin_add_action_widget(plugin, applet->button);
    add_context_menu_items(applet);
    g_signal_connect(plugin, "configure-plugin",
                     G_CALLBACK(configure_plugin), applet);
    xfce_panel_plugin_menu_show_configure(plugin);
    g_signal_connect(plugin, "about", G_CALLBACK(about_plugin), applet);
    xfce_panel_plugin_menu_show_about(plugin);
    g_signal_connect(plugin, "orientation-changed",
                     G_CALLBACK(orientation_changed), applet);
    g_signal_connect(plugin, "size-changed",
                     G_CALLBACK(panel_size_changed), applet);
    orientation_changed(plugin, xfce_panel_plugin_get_orientation(plugin),
                        applet);
    panel_size_changed(plugin, xfce_panel_plugin_get_size(plugin), applet);

    build_popover(applet);
    g_signal_connect(applet->popover, "map", G_CALLBACK(popup_mapped), applet);
    g_signal_connect(applet->popover, "unmap", G_CALLBACK(popup_unmapped), applet);
    gtk_menu_button_set_popup(GTK_MENU_BUTTON(applet->button),
                              applet->popover);
    gtk_widget_show_all(applet->button);
    gtk_widget_hide(applet->warning);
    gtk_widget_hide(applet->status);
    gtk_widget_show_all(applet->popover);
    gtk_widget_hide(applet->update_link);
    apply_display_options(applet);

    applet->refresh_source = g_timeout_add_seconds(
        applet->refresh_minutes * 60, refresh_timeout, applet);
    fetch_weather(applet);
    if (applet->auto_location)
        fetch_auto_location(applet);
    check_for_updates(applet, FALSE, FALSE);
}

XFCE_PANEL_PLUGIN_REGISTER(construct_plugin)
