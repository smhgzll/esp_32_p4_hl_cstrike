// C++ allocations of the menu go to the simulated heap as well.
#include <cstdlib>
#include <new>
void *operator new(std::size_t size) { return malloc(size ? size : 1); }
void *operator new[](std::size_t size) { return malloc(size ? size : 1); }
void operator delete(void *p) noexcept { free(p); }
void operator delete[](void *p) noexcept { free(p); }
void operator delete(void *p, std::size_t) noexcept { free(p); }
void operator delete[](void *p, std::size_t) noexcept { free(p); }
