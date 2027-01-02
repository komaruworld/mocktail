#ifndef MOCKTAIL_COMPAT_BIONIC_PRCTL_RUNTIME_H_
#define MOCKTAIL_COMPAT_BIONIC_PRCTL_RUNTIME_H_

#include <pthread.h>

namespace mocktail::compat {

using ThreadNameObserver = void (*)(const char* name) noexcept;

// Registers an optional callback invoked after PR_SET_NAME or
// pthread_setname_np(pthread_self(), ...) succeeds. Pass nullptr to clear.
void ConfigureBionicPrctlThreadNameObserver(
    ThreadNameObserver observer) noexcept;

}  // namespace mocktail::compat

extern "C" {

int mocktail_bionic_prctl(int option, unsigned long argument2,
                          unsigned long argument3, unsigned long argument4,
                          unsigned long argument5);

int mocktail_bionic_pthread_setname_np(pthread_t thread, const char* name);

}  // extern "C"

#endif  // MOCKTAIL_COMPAT_BIONIC_PRCTL_RUNTIME_H_
