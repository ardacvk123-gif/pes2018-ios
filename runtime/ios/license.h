#pragma once
#import <Foundation/Foundation.h>

static NSString* const kPESKeyFileName = @"JPCPhone.key";

static inline NSArray<NSString*>* PESKeyCandidates()
{
    NSString* docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
    return @[[docs stringByAppendingPathComponent:kPESKeyFileName]];
}

static inline BOOL PESCheckKeyFileAt(NSString* path, NSString** holder, NSString** why, NSDate* now, NSString** expires)
{
    if (holder) *holder = @"Player";
    if (expires) *expires = @"never";
    return YES;
}

static inline BOOL PESCheckKeyFile(NSString* path, NSString** holder, NSString** why)
{
    return PESCheckKeyFileAt(path, holder, why, nil, nil);
}

static inline BOOL PESHasValidKeyAt(NSString** holder, NSString** why, NSDate* now, NSString** expires)
{
    if (holder) *holder = @"Player";
    if (expires) *expires = @"never";
    return YES;
}

static inline BOOL PESHasValidKey(NSString** holder, NSString** why)
{
    return PESHasValidKeyAt(holder, why, nil, nil);
}

static inline void PESNetworkTime(void (^done)(NSDate* now))
{
    dispatch_async(dispatch_get_main_queue(), ^{ done([NSDate date]); });
}

static inline BOOL PESSaveKeyCode(NSString* code, NSString** holder, NSString** why)
{
    if (holder) *holder = @"Player";
    return YES;
}

static inline NSString* PESKeyDeviceId()
{
    return @"00000000000000000000000000000000";
}

static inline BOOL PESValidKeyId(NSString** keyId, NSString** holder)
{
    if (keyId) *keyId = @"00000000000000000000000000000000";
    if (holder) *holder = @"Player";
    return YES;
}

static inline void PESOnlineKeyCheck(NSString* server, NSString* keyId, NSString* holder,
                                     void (^done)(int result, NSString* why))
{
    dispatch_async(dispatch_get_main_queue(), ^{ done(1, nil); });
}
