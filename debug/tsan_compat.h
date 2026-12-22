// Forced into the ThreadSanitizer build only. GCC 11's ThreadSanitizer does not
// track pthread_cond_clockwait, so it misses the unlock inside a timed wait and
// reports a false double lock. Without this macro libstdc++ uses a tracked wait.
#include <bits/c++config.h>
#undef _GLIBCXX_USE_PTHREAD_COND_CLOCKWAIT
