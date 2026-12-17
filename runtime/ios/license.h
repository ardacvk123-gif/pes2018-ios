#pragma once
// The launcher key (JPCPhone.key): PLAY needs a key file signed with the owner's private
// key (tools/keys/make_key.py). Only the public key is here. The file is four lines:
//     PES2018 key v1
//     name: <holder>
//     expires: <YYYY-MM-DD or never>
//     sig: <base64 ECDSA P-256 / SHA-256 signature of the first three lines>
#import <Foundation/Foundation.h>
#import <Security/Security.h>

static NSString* const kPESKeyFileName = @"JPCPhone.key";
static NSString* const kPESKeyPublic =
    @"BHjR2wC/oF3cg8jUQoolppTol0LPgkDM5xHio1cns6o9ArGeg1yCNsi0PmixZVW+1AQgwGG/QGMhxr02+i6k9eU=";

// Where a key the player added may be: Documents (Files app), its Inbox (Open in…),
// Mods (the inbox import's place for unknown files) and Downloads.
static inline NSArray<NSString*>* PESKeyCandidates()
{
    NSString* docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
    NSMutableArray* out = [NSMutableArray array];
    for (NSString* sub in @[@"", @"Inbox", @"Mods", @"Downloads"])
        [out addObject:[[docs stringByAppendingPathComponent:sub] stringByAppendingPathComponent:kPESKeyFileName]];
    return out;
}

// Checks one key file. On success `holder` is its name; otherwise `why` says what is wrong (Thai).
// `now` is the time to judge expiry by (network time when known); nil uses the device clock.
// `expires` gets the key's expiry text ("never" or YYYY-MM-DD) once the signature checks out.
static inline BOOL PESCheckKeyFileAt(NSString* path, NSString** holder, NSString** why, NSDate* now, NSString** expires)
{
    NSString* text = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil];
    if (!text) { if (why) *why = @"ไม่พบไฟล์กุญแจ JPCPhone.key"; return NO; }
    NSMutableArray<NSString*>* lines = [NSMutableArray array];
    for (NSString* line in [text componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet])
        if (line.length) [lines addObject:[line stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet]];
    if (lines.count < 4 || ![lines[0] isEqualToString:@"PES2018 key v1"] || ![lines[1] hasPrefix:@"name: "] ||
        ![lines[2] hasPrefix:@"expires: "] || ![lines[3] hasPrefix:@"sig: "])
    { if (why) *why = @"ไฟล์กุญแจไม่ถูกรูปแบบ"; return NO; }

    NSData* body = [[NSString stringWithFormat:@"%@\n%@\n%@", lines[0], lines[1], lines[2]] dataUsingEncoding:NSUTF8StringEncoding];
    NSData* sig = [[NSData alloc] initWithBase64EncodedString:[lines[3] substringFromIndex:5] options:0];
    NSData* pub = [[NSData alloc] initWithBase64EncodedString:kPESKeyPublic options:0];
    NSDictionary* attrs = @{(id)kSecAttrKeyType: (id)kSecAttrKeyTypeECSECPrimeRandom,
                            (id)kSecAttrKeyClass: (id)kSecAttrKeyClassPublic,
                            (id)kSecAttrKeySizeInBits: @256};
    SecKeyRef key = pub ? SecKeyCreateWithData((__bridge CFDataRef)pub, (__bridge CFDictionaryRef)attrs, NULL) : NULL;
    BOOL ok = key && sig && SecKeyVerifySignature(key, kSecKeyAlgorithmECDSASignatureMessageX962SHA256,
                                                  (__bridge CFDataRef)body, (__bridge CFDataRef)sig, NULL);
    if (key) CFRelease(key);
    if (!ok) { if (why) *why = @"ไฟล์กุญแจไม่ถูกต้อง (ลายเซ็นไม่ผ่าน)"; return NO; }

    NSString* expiry = [lines[2] substringFromIndex:9];
    if (expires) *expires = expiry;
    if (![expiry isEqualToString:@"never"]) {
        NSDateFormatter* f = [NSDateFormatter new];
        f.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
        f.calendar = [NSCalendar calendarWithIdentifier:NSCalendarIdentifierGregorian];
        f.dateFormat = @"yyyy-MM-dd";
        NSDate* end = [f dateFromString:expiry];
        if (!end || [[end dateByAddingTimeInterval:86400] compare:(now ?: [NSDate date])] != NSOrderedDescending)
        { if (why) *why = [NSString stringWithFormat:@"ไฟล์กุญแจหมดอายุแล้ว (%@)", expiry]; return NO; }
    }
    if (holder) *holder = [lines[1] substringFromIndex:6];
    return YES;
}

static inline BOOL PESCheckKeyFile(NSString* path, NSString** holder, NSString** why)
{
    return PESCheckKeyFileAt(path, holder, why, nil, nil);
}

// The first valid key among the candidates, judged at `now` (nil: the device clock).
static inline BOOL PESHasValidKeyAt(NSString** holder, NSString** why, NSDate* now, NSString** expires)
{
    NSString* firstWhy = nil;
    for (NSString* path in PESKeyCandidates()) {
        NSString* reason = nil;
        if (PESCheckKeyFileAt(path, holder, &reason, now, expires)) return YES;
        if (!firstWhy || [firstWhy hasPrefix:@"ไม่พบ"]) firstWhy = reason;
    }
    if (why) *why = firstWhy;
    return NO;
}

static inline BOOL PESHasValidKey(NSString** holder, NSString** why)
{
    return PESHasValidKeyAt(holder, why, nil, nil);
}

// The time from the network, so a key's expiry cannot be dodged by setting the phone's date
// back: the Date header of an HTTPS reply (Apple's, then Google's, then Cloudflare's). The
// latest time ever seen is kept, so a clock set back after a check does not help either.
// `done` runs on the main queue with nil when no server answered.
static inline void PESNetworkTime(void (^done)(NSDate* now))
{
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSDate* date = nil;
        for (NSString* host in @[@"https://www.apple.com", @"https://www.google.com", @"https://www.cloudflare.com"]) {
            NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:host]];
            request.HTTPMethod = @"HEAD";
            request.timeoutInterval = 8;
            request.cachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
            __block NSString* header = nil;
            dispatch_semaphore_t answered = dispatch_semaphore_create(0);
            [[NSURLSession.sharedSession dataTaskWithRequest:request completionHandler:^(NSData*, NSURLResponse* response, NSError*) {
                if ([response isKindOfClass:NSHTTPURLResponse.class])
                    header = ((NSHTTPURLResponse*)response).allHeaderFields[@"Date"];
                dispatch_semaphore_signal(answered);
            }] resume];
            dispatch_semaphore_wait(answered, dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC));
            if (!header) continue;
            NSDateFormatter* f = [NSDateFormatter new];
            f.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
            f.dateFormat = @"EEE, dd MMM yyyy HH:mm:ss zzz";
            if ((date = [f dateFromString:header])) break;
        }
        if (date) {
            NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
            NSDate* seen = [d objectForKey:@"key_latest_time"];
            if ([seen isKindOfClass:NSDate.class] && [seen compare:date] == NSOrderedDescending) date = seen;
            [d setObject:date forKey:@"key_latest_time"];
        }
        dispatch_async(dispatch_get_main_queue(), ^{ done(date); });
    });
}

// A key sent as one line (the key maker page's "PES18-..." code): decodes it, checks it and,
// when good, saves it as Documents/JPCPhone.key.
static inline BOOL PESSaveKeyCode(NSString* code, NSString** holder, NSString** why)
{
    NSString* c = [code stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if (![c hasPrefix:@"PES18-"]) { if (why) *why = @"โค้ดกุญแจต้องขึ้นต้นด้วย PES18-"; return NO; }
    NSMutableString* b = [[c substringFromIndex:6] mutableCopy];
    [b replaceOccurrencesOfString:@"-" withString:@"+" options:0 range:NSMakeRange(0, b.length)];
    [b replaceOccurrencesOfString:@"_" withString:@"/" options:0 range:NSMakeRange(0, b.length)];
    while (b.length % 4) [b appendString:@"="];
    NSData* data = [[NSData alloc] initWithBase64EncodedString:b options:NSDataBase64DecodingIgnoreUnknownCharacters];
    if (!data) { if (why) *why = @"โค้ดกุญแจไม่ครบหรือพิมพ์ผิด"; return NO; }
    NSString* tmp = [NSTemporaryDirectory() stringByAppendingPathComponent:kPESKeyFileName];
    [data writeToFile:tmp atomically:YES];
    BOOL ok = PESCheckKeyFile(tmp, holder, why);
    if (ok) {
        NSString* target = PESKeyCandidates().firstObject;
        [NSFileManager.defaultManager removeItemAtPath:target error:nil];
        ok = [data writeToFile:target atomically:YES];
        if (!ok && why) *why = @"บันทึกไฟล์กุญแจไม่สำเร็จ";
    }
    [NSFileManager.defaultManager removeItemAtPath:tmp error:nil];
    return ok;
}
