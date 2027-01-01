// The page's server, for the part of the app that is written against UIKit.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Serves the directory on a thread of its own, and says the page's address; null with the reason
// in `why' where it cannot.
const char* page_begin(const char* directory, const char** why);
// The app goes on after it was suspended, which took its sockets.
void page_renew(void);

#ifdef __cplusplus
}
#endif
