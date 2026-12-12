#ifndef RATINGCARD_H
#define RATINGCARD_H

// A card over a dimmed page with five stars for one track. A star sets the
// rating at once; tapping the highest lit star again takes it away.
void ratingcard_show(const char *path, const char *title);

#endif /* RATINGCARD_H */
