/* What this computer knows about its network, for the information screen. */
#ifndef SIM_NETINFO_H
#define SIM_NETINFO_H

/* host and port are the broker's; update_dir is the updater's folder or NULL. */
void netinfo_init(const char *host, int port, const char *update_dir);

#endif /* SIM_NETINFO_H */
