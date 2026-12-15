/* The Trash on a Mac: NSFileManager's trashItemAtURL (macOS 10.8 and later), which puts the file where the Finder would and lets "Put Back" work. */
#import <Foundation/Foundation.h>

#include "trash.h"

int trash_file(const char *path, const char **err) {
    @autoreleasepool {
        NSString *p = [NSString stringWithUTF8String:path ? path : ""];
        NSError *error = nil;
        NSURL *url = [NSURL fileURLWithPath:p];
        if (!path || ![[NSFileManager defaultManager] trashItemAtURL:url resultingItemURL:nil error:&error]) {
            if (err) *err = "the file could not be moved to the Trash";
            return 0;
        }
    }
    return 1;
}
