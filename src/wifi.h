#ifndef FBDESK_WIFI_H
#define FBDESK_WIFI_H

#define WIFI_SSID_MAX 64
#define WIFI_MAX_NETWORKS 24

enum WifiBackend {
    WIFI_BACKEND_WPA_CLI = 0,
    WIFI_BACKEND_IWCTL,
    WIFI_BACKEND_COUNT,
    WIFI_BACKEND_NONE = -1,
    WIFI_BACKEND_UNAVAILABLE = -2
};

struct WifiNetwork {
    char ssid[WIFI_SSID_MAX];
    int signal;              /* 0..100 */
    int secured;
    int connected;
};

struct WifiStatus {
    int enabled;
    int connected;
    char ssid[WIFI_SSID_MAX];
};

const char *wifi_backend_name(int backend);
int wifi_backend_available(int backend);
int wifi_default_backend(void);
int wifi_network_saved(int backend, const char *ssid);

/* Query radio state and current SSID.  Returns 0 on success, -1 if the
 * backend command is missing or fails. */
int wifi_status(int backend, struct WifiStatus *st);

/* Enable/disable the radio.  Returns 0 on success. */
int wifi_set_enabled(int backend, int on);

/* Scan and return the number of unique networks (<= max), or -1 on error. */
int wifi_scan(int backend, struct WifiNetwork *list, int max);

/* Connect to a network.  password may be NULL for an open network. */
int wifi_connect(int backend, const char *ssid, const char *password);

/* Connect to a hidden network.  wpa_cli sets scan_ssid; iwctl uses
 * connect-hidden.  password may be NULL for an open network. */
int wifi_connect_hidden(int backend, const char *ssid, const char *password);

#endif
