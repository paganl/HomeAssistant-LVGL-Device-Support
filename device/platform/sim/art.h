/* Album art: fetching and decoding covers, where the build has a network
 * library. Without one these do nothing and the music page keeps its disc. */
#ifndef PANEL_ART_H
#define PANEL_ART_H

/* Start the fetcher and tell the panel about it. Call after panel_init(). */
void art_init(void);

/* Hand a finished cover to the panel. Call often, from the thread that runs
 * LVGL. */
void art_poll(void);

#endif /* PANEL_ART_H */
