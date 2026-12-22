/* Network details on a Raspberry Pi (Linux), and what a Mac running the
 * simulator can say: the address, the host name and the broker. */
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#ifdef __linux__
#include <linux/wireless.h>
#endif

#include "netinfo.h"
#include "panel.h"

static char broker[72];
static char result_path[240];

#ifdef __linux__
/* The first wireless interface the kernel lists, and its signal in dBm. */
static bool wireless(char *interface, size_t size, int *level)
{
    FILE *file = fopen("/proc/net/wireless", "r");
    if (file == NULL) {
        return false;
    }
    char line[200];
    bool found = false;
    while (!found && fgets(line, sizeof(line), file) != NULL) {
        char name[32];
        int status;
        float quality, signal;
        if (sscanf(line, " %31[^:]: %x %f. %f.", name, &status, &quality, &signal) == 4 ||
            sscanf(line, " %31[^:]: %x %f %f", name, &status, &quality, &signal) == 4) {
            snprintf(interface, size, "%s", name);
            *level = (int)signal;
            found = true;
        }
    }
    fclose(file);
    return found;
}

static void network_name(const char *interface, char *dest, size_t size)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return;
    }
    char name[IW_ESSID_MAX_SIZE + 1] = "";
    struct iwreq request;
    memset(&request, 0, sizeof(request));
    snprintf(request.ifr_name, sizeof(request.ifr_name), "%s", interface);
    request.u.essid.pointer = name;
    request.u.essid.length = IW_ESSID_MAX_SIZE;
    if (ioctl(fd, SIOCGIWESSID, &request) == 0) {
        name[request.u.essid.length < IW_ESSID_MAX_SIZE ? request.u.essid.length
                                                         : IW_ESSID_MAX_SIZE] = '\0';
        snprintf(dest, size, "%s", name);
    }
    close(fd);
}

static void hardware_address(const char *interface, char *dest, size_t size)
{
    char path[80];
    snprintf(path, sizeof(path), "/sys/class/net/%s/address", interface);
    FILE *file = fopen(path, "r");
    if (file != NULL) {
        char text[32] = "";
        if (fscanf(file, "%31s", text) == 1) {
            snprintf(dest, size, "%s", text);
        }
        fclose(file);
    }
}
#endif

/* The address of the named interface, or of the first one that is up and is
 * not the loopback. Says which interface it was. */
static void address(const char *wanted, char *interface, size_t interface_size, char *dest,
                    size_t size)
{
    struct ifaddrs *list;
    if (getifaddrs(&list) != 0) {
        return;
    }
    for (struct ifaddrs *entry = list; entry != NULL; entry = entry->ifa_next) {
        if (entry->ifa_addr == NULL || entry->ifa_addr->sa_family != AF_INET ||
            (entry->ifa_flags & IFF_LOOPBACK) != 0 || (entry->ifa_flags & IFF_UP) == 0 ||
            (wanted[0] != '\0' && strcmp(wanted, entry->ifa_name) != 0)) {
            continue;
        }
        char text[INET_ADDRSTRLEN] = "";
        inet_ntop(AF_INET, &((struct sockaddr_in *)entry->ifa_addr)->sin_addr, text, sizeof(text));
        snprintf(dest, size, "%s", text);
        snprintf(interface, interface_size, "%s", entry->ifa_name);
        break;
    }
    freeifaddrs(list);
}

static void network(panel_network_t *out)
{
    char interface[32] = "";
    char used[32] = "";
#ifdef __linux__
    int level = 0;
    if (wireless(interface, sizeof(interface), &level)) {
        address(interface, used, sizeof(used), out->ip, sizeof(out->ip));
    }
    if (out->ip[0] != '\0') {
        /* The wireless interface has an address: that is the connection. */
        snprintf(out->connection, sizeof(out->connection), "wifi");
        out->rssi = level;
        network_name(interface, out->ssid, sizeof(out->ssid));
    } else {
        address("", used, sizeof(used), out->ip, sizeof(out->ip));
        if (out->ip[0] != '\0') {
            snprintf(out->connection, sizeof(out->connection), "ethernet");
        }
    }
    if (used[0] != '\0') {
        hardware_address(used, out->mac, sizeof(out->mac));
    }
#else
    address(interface, used, sizeof(used), out->ip, sizeof(out->ip));
#endif
    gethostname(out->host, sizeof(out->host) - 1);
    snprintf(out->broker, sizeof(out->broker), "%s", broker);
    if (result_path[0] != '\0') {
        /* "ok 0.2.1" or "failed 0.2.1 health", as the updater left it. */
        FILE *file = fopen(result_path, "r");
        if (file != NULL) {
            char state[16] = "", version[20] = "", reason[20] = "";
            int fields = fscanf(file, "%15s %19s %19s", state, version, reason);
            fclose(file);
            if (fields >= 2 && strcmp(state, "ok") == 0) {
                snprintf(out->update, sizeof(out->update), "OK, %s", version);
            } else if (fields >= 2) {
                snprintf(out->update, sizeof(out->update), "%s (%s)", version,
                         fields == 3 ? reason : state);
            }
        }
    }
}

void netinfo_init(const char *host, int port, const char *update_dir)
{
    snprintf(broker, sizeof(broker), "%s:%d", host, port);
    if (update_dir != NULL) {
        snprintf(result_path, sizeof(result_path), "%s/result", update_dir);
    }
    panel_set_network_handler(network);
}
