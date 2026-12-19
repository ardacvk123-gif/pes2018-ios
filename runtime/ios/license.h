#pragma once
// The launcher key (JPCPhone.key): PLAY needs a key file signed with the owner's private
// key (tools/keys/make_key.py). Only the public key is here. The file is four lines:
//     PES2018 key v1
//     name: <holder>
//     expires: <YYYY-MM-DD or never>
//     sig: <base64 ECDSA P-256 / SHA-256 signature of the first three lines>
#import <Foundation/Foundation.h>
#import <Security/Security.h>
#import <CommonCrypto/CommonDigest.h>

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

// ---- online key check (the stats worker's POST /key) --------------------------------
// A key file can be copied to anyone, so PLAY also asks the owner's server whether this
// key is still allowed and on how many devices it is used: the owner can revoke a key, and
// each key works on a limited number of devices (2 unless the owner sets another number).

// This device's id for the key check: random, kept in the Keychain so that deleting and
// reinstalling the app does not make it a new device (and use up one of the key's places).
static inline NSString* PESKeyDeviceId()
{
    NSDictionary* query = @{(id)kSecClass: (id)kSecClassGenericPassword,
                            (id)kSecAttrService: @"pes18.key.device",
                            (id)kSecAttrAccount: @"device",
                            (id)kSecReturnData: @YES};
    CFTypeRef found = NULL;
    if (SecItemCopyMatching((__bridge CFDictionaryRef)query, &found) == errSecSuccess && found) {
        NSString* id_ = [[NSString alloc] initWithData:(__bridge_transfer NSData*)found encoding:NSUTF8StringEncoding];
        if (id_.length == 32) return id_;
    }
    NSString* id_ = [[[NSUUID UUID].UUIDString stringByReplacingOccurrencesOfString:@"-" withString:@""] lowercaseString];
    NSDictionary* add = @{(id)kSecClass: (id)kSecClassGenericPassword,
                          (id)kSecAttrService: @"pes18.key.device",
                          (id)kSecAttrAccount: @"device",
                          (id)kSecAttrAccessible: (id)kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly,
                          (id)kSecValueData: [id_ dataUsingEncoding:NSUTF8StringEncoding]};
    SecItemDelete((__bridge CFDictionaryRef)@{(id)kSecClass: (id)kSecClassGenericPassword,
                                              (id)kSecAttrService: @"pes18.key.device"});
    SecItemAdd((__bridge CFDictionaryRef)add, NULL);
    return id_;
}

// The valid key on the phone: its id (the first 32 hex digits of SHA-256 over its
// signature, the same for every copy of that key) and its holder's name.
static inline BOOL PESValidKeyId(NSString** keyId, NSString** holder)
{
    for (NSString* path in PESKeyCandidates()) {
        NSString* h = nil;
        if (!PESCheckKeyFileAt(path, &h, nil, NSDate.distantPast, nil)) continue;
        NSString* text = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil];
        for (NSString* line in [text componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet]) {
            NSString* t = [line stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
            if (![t hasPrefix:@"sig: "]) continue;
            NSData* sig = [[t substringFromIndex:5] dataUsingEncoding:NSUTF8StringEncoding];
            unsigned char digest[CC_SHA256_DIGEST_LENGTH];
            CC_SHA256(sig.bytes, (CC_LONG)sig.length, digest);
            NSMutableString* hex = [NSMutableString string];
            for (int i = 0; i < 16; i++) [hex appendFormat:@"%02x", digest[i]];
            if (keyId) *keyId = hex;
            if (holder) *holder = h;
            return YES;
        }
    }
    return NO;
}

// Asks `server` (no trailing slash) about the key. `done` runs on the main queue with
// 1 allowed, 0 refused (`why` says why, in Thai), -1 no answer, 2 the server has no key
// check yet (an older worker): let it play.
static inline void PESOnlineKeyCheck(NSString* server, NSString* keyId, NSString* holder,
                                     void (^done)(int result, NSString* why))
{
    NSURL* url = [NSURL URLWithString:[server stringByAppendingString:@"/key"]];
    if (!url) { done(-1, nil); return; }
    NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:url];
    request.HTTPMethod = @"POST";
    request.timeoutInterval = 10;
    [request setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
    request.HTTPBody = [NSJSONSerialization dataWithJSONObject:@{@"key": keyId ?: @"", @"device": PESKeyDeviceId(),
                                                                 @"name": holder ?: @""} options:0 error:nil];
    NSURLSessionConfiguration* cfg = [NSURLSessionConfiguration ephemeralSessionConfiguration];
    [[[NSURLSession sessionWithConfiguration:cfg] dataTaskWithRequest:request
        completionHandler:^(NSData* data, NSURLResponse* response, NSError* error) {
        int result = -1;
        NSString* why = nil;
        const NSInteger status = [response isKindOfClass:NSHTTPURLResponse.class] ? ((NSHTTPURLResponse*)response).statusCode : 0;
        id obj = data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
        if (status == 404) result = 2;
        else if ([obj isKindOfClass:NSDictionary.class] && obj[@"ok"]) {
            result = [obj[@"ok"] boolValue] ? 1 : 0;
            NSString* reason = [obj[@"reason"] isKindOfClass:NSString.class] ? obj[@"reason"] : @"";
            if ([reason isEqualToString:@"revoked"])
                why = @"กุญแจนี้ถูกยกเลิกแล้ว ติดต่อ JPCPhone เพื่อขอกุญแจใหม่";
            else if ([reason isEqualToString:@"devices"])
                why = [NSString stringWithFormat:@"กุญแจนี้ใช้ครบ %@ เครื่องแล้ว ใช้กับเครื่องอื่นเพิ่มไม่ได้ ติดต่อ JPCPhone",
                       obj[@"max"] ?: @"2"];
            else if (!result) why = @"เซิร์ฟเวอร์ไม่อนุญาตให้ใช้กุญแจนี้";
        }
        dispatch_async(dispatch_get_main_queue(), ^{ done(result, why); });
    }] resume];
}
