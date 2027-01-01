// SPDX-License-Identifier: MIT
#ifndef TPP_GTK_SCROLL_SHIM_TEST_MOCKS_H
#define TPP_GTK_SCROLL_SHIM_TEST_MOCKS_H

typedef struct {
    int source;
} MockDevice;

typedef struct {
    MockDevice *device;
    double dx;
    double dy;
    int is_stop;
} MockEvent;

#endif /* TPP_GTK_SCROLL_SHIM_TEST_MOCKS_H */
