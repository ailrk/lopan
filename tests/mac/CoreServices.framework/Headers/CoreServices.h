/*
 * What src/os_posix.c takes from Apple's CoreServices, and no more: the few names, written from Apple's
 * documentation, so that the macOS build can be compiled and linked on Linux (tests/mac/build.sh). Never on a
 * Mac: there the system's own is used. A name used in os_posix.c and missing here is a compiler's error;
 * one whose type is wrong here is found only on a Mac.
 */

#ifndef LOPAN_TEST_CORESERVICES_H
#define LOPAN_TEST_CORESERVICES_H

#include <dispatch/dispatch.h>
#include <stddef.h>
#include <stdint.h>

/* CoreFoundation */

typedef void const *CFTypeRef;
typedef struct __CFAllocator const *CFAllocatorRef;
typedef struct __CFString const *CFStringRef;
typedef struct __CFArray const *CFArrayRef;
typedef struct __CFArray *CFMutableArrayRef;
typedef signed long CFIndex;
typedef unsigned char Boolean;
typedef uint32_t CFStringEncoding;
typedef double CFTimeInterval;

typedef struct {
    CFIndex version;
    void const *(*retain)(CFAllocatorRef allocator, void const *value);
    void (*release)(CFAllocatorRef allocator, void const *value);
    CFStringRef (*copyDescription)(void const *value);
    Boolean (*equal)(void const *a, void const *b);
} CFArrayCallBacks;
extern CFArrayCallBacks const kCFTypeArrayCallBacks;

enum {
    kCFStringEncodingUTF8 = 0x08000100
};

CFMutableArrayRef CFArrayCreateMutable(CFAllocatorRef allocator, CFIndex capacity, CFArrayCallBacks const *callbacks);
void CFArrayAppendValue(CFMutableArrayRef array, void const *value);
CFIndex CFArrayGetCount(CFArrayRef array);
CFStringRef CFStringCreateWithCString(CFAllocatorRef allocator, char const *s, CFStringEncoding encoding);
void CFRelease(CFTypeRef cf);

/* FSEvents */

typedef struct __FSEventStream *FSEventStreamRef;
typedef struct __FSEventStream const *ConstFSEventStreamRef;
typedef uint32_t FSEventStreamCreateFlags;
typedef uint32_t FSEventStreamEventFlags;
typedef uint64_t FSEventStreamEventId;

typedef struct {
    CFIndex version;
    void *info;
    void const *(*retain)(void const *info);
    void (*release)(void const *info);
    CFStringRef (*copyDescription)(void const *info);
} FSEventStreamContext;

typedef void (*FSEventStreamCallback)(ConstFSEventStreamRef stream, void *info, size_t count, void *paths,
                                      FSEventStreamEventFlags const *flags, FSEventStreamEventId const *ids);

enum {
    kFSEventStreamCreateFlagNoDefer = 0x00000002,
    kFSEventStreamCreateFlagFileEvents = 0x00000010,
    kFSEventStreamEventFlagMustScanSubDirs = 0x00000001,
    kFSEventStreamEventFlagRootChanged = 0x00000020
};
#define kFSEventStreamEventIdSinceNow 0xFFFFFFFFFFFFFFFFull

FSEventStreamRef FSEventStreamCreate(CFAllocatorRef allocator, FSEventStreamCallback callback,
                                     FSEventStreamContext *context, CFArrayRef paths, FSEventStreamEventId since,
                                     CFTimeInterval latency, FSEventStreamCreateFlags flags);
void FSEventStreamSetDispatchQueue(FSEventStreamRef stream, dispatch_queue_t queue);
Boolean FSEventStreamStart(FSEventStreamRef stream);
void FSEventStreamStop(FSEventStreamRef stream);
void FSEventStreamInvalidate(FSEventStreamRef stream);
void FSEventStreamRelease(FSEventStreamRef stream);

#endif
