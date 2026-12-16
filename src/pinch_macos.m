/* The pinch on a Mac: a local event monitor for magnify events, which AppKit sends to the window under the pointer however SDL has set its view up. The monitor runs on the main
 * thread, the one the program's loop is on, so the sum needs no lock. The event goes on to SDL as it was. */
#import <Cocoa/Cocoa.h>

#include "pinch.h"

static double g_sum;
static id g_monitor;
static void (*g_wake)(void);

void pinch_feed(double delta) { g_sum += delta; }

double pinch_take(void) {
    double was = g_sum;
    g_sum = 0.0;
    return was;
}

void pinch_init(void (*wake)(void)) {
    if (g_monitor) return;
    g_wake = wake;
    g_monitor = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskMagnify handler:^NSEvent *(NSEvent *event) {
        pinch_feed((double)[event magnification]);
        if (g_wake) g_wake();
        return event;
    }];
}
