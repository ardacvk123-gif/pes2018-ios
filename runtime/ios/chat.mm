// The launcher's chat room (chat.h). Messages come from the stats worker:
//   GET  /chat?after=<id>  -> { messages: [{ id, name, text, at }] }  (the last 60 when after=0)
//   POST /chat { device, name, text, image? } -> { ok, reason? }
//        image = a base64 JPEG (at most ~250 KB, resized here to 800 px)
//   GET  /chat/img?id=<n>  -> the JPEG of a message whose "image" is n
// The list is polled every 4 s while the room is open. Nicknames are the player's
// own choice, kept on the phone; the worker keeps the device id only to block
// a spammer (chat_bans) and to hold each device to one message every 3 s.
#import "chat.h"

namespace
{
    UIColor* Lime() { return [UIColor colorWithRed:0.776 green:1.0 blue:0.239 alpha:1]; }
    NSString* const kNameKey = @"chat_name";

    // Fits a photo into maxSide pixels and compresses it to a JPEG under maxBytes.
    NSData* ChatJPEG(UIImage* image, CGFloat maxSide, NSUInteger maxBytes)
    {
        for (CGFloat side = maxSide; side >= 320; side *= 0.75) {
            const CGSize in = image.size;
            const CGFloat k = MIN(1.0, side / MAX(in.width, in.height));
            const CGSize out = CGSizeMake(floor(in.width * k), floor(in.height * k));
            UIGraphicsImageRendererFormat* fmt = [UIGraphicsImageRendererFormat preferredFormat];
            fmt.scale = 1;
            fmt.opaque = YES;
            UIImage* small = [[[UIGraphicsImageRenderer alloc] initWithSize:out format:fmt]
                imageWithActions:^(UIGraphicsImageRendererContext*) { [image drawInRect:CGRectMake(0, 0, out.width, out.height)]; }];
            for (CGFloat q = 0.65; q >= 0.3; q -= 0.12) {
                NSData* jpg = UIImageJPEGRepresentation(small, q);
                if (jpg.length && jpg.length <= maxBytes) return jpg;
            }
        }
        return nil;
    }
}

// Full-screen view of one chat photo; a tap anywhere closes it.
@interface PESChatPhotoViewController : UIViewController
@property(nonatomic, strong) UIImage* image;
@end

@implementation PESChatPhotoViewController
- (void)viewDidLoad
{
    [super viewDidLoad];
    self.view.backgroundColor = [UIColor colorWithWhite:0 alpha:0.92];
    UIImageView* iv = [[UIImageView alloc] initWithImage:self.image];
    iv.contentMode = UIViewContentModeScaleAspectFit;
    iv.frame = self.view.bounds;
    iv.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    [self.view addSubview:iv];
    [self.view addGestureRecognizer:[[UITapGestureRecognizer alloc] initWithTarget:self action:@selector(close)]];
}
- (void)close { [self dismissViewControllerAnimated:YES completion:nil]; }
@end

@implementation PESChatViewController
{
    NSString* _server;
    NSString* _device;
    NSMutableArray<NSDictionary*>* _messages;
    long long _lastId;
    UITableView* _table;
    UITextField* _field;
    UIButton* _send;
    UIButton* _photo;
    NSCache<NSNumber*, UIImage*>* _images;
    NSMutableSet<NSNumber*>* _imageLoading;
    UILabel* _note;
    UILabel* _online;
    NSTimer* _timer;
    bool _loading;
    NSLayoutConstraint* _bottom;
}

- (instancetype)initWithServer:(NSString*)server device:(NSString*)device
{
    if ((self = [super initWithNibName:nil bundle:nil])) {
        _server = server;
        _device = device;
        _messages = [NSMutableArray array];
        _images = [NSCache new];
        _images.countLimit = 60;
        _imageLoading = [NSMutableSet set];
        self.modalPresentationStyle = UIModalPresentationOverFullScreen;
    }
    return self;
}

- (void)viewDidLoad
{
    [super viewDidLoad];
    self.view.backgroundColor = [UIColor colorWithWhite:0 alpha:0.55];

    UIView* card = [UIView new];
    card.translatesAutoresizingMaskIntoConstraints = NO;
    card.backgroundColor = [UIColor colorWithRed:0.07 green:0.09 blue:0.08 alpha:0.97];
    card.layer.cornerRadius = 18;
    card.layer.borderWidth = 1;
    card.layer.borderColor = [Lime() colorWithAlphaComponent:0.4].CGColor;
    [self.view addSubview:card];

    UILabel* title = [UILabel new];
    title.translatesAutoresizingMaskIntoConstraints = NO;
    title.text = @"💬 แชทผู้เล่น";
    title.textColor = UIColor.whiteColor;
    title.font = [UIFont systemFontOfSize:17 weight:UIFontWeightBold];
    [card addSubview:title];

    _online = [UILabel new];
    _online.translatesAutoresizingMaskIntoConstraints = NO;
    _online.textColor = [UIColor colorWithWhite:1 alpha:0.7];
    _online.font = [UIFont systemFontOfSize:13 weight:UIFontWeightMedium];
    [card addSubview:_online];

    UIButton* nameButton = [UIButton buttonWithType:UIButtonTypeSystem];
    nameButton.translatesAutoresizingMaskIntoConstraints = NO;
    [nameButton setTitle:@"เปลี่ยนชื่อ" forState:UIControlStateNormal];
    [nameButton setTitleColor:Lime() forState:UIControlStateNormal];
    [nameButton addTarget:self action:@selector(askName) forControlEvents:UIControlEventTouchUpInside];
    [card addSubview:nameButton];

    UIButton* close = [UIButton buttonWithType:UIButtonTypeSystem];
    close.translatesAutoresizingMaskIntoConstraints = NO;
    [close setTitle:@"ปิด" forState:UIControlStateNormal];
    [close setTitleColor:UIColor.whiteColor forState:UIControlStateNormal];
    [close addTarget:self action:@selector(closeTapped) forControlEvents:UIControlEventTouchUpInside];
    [card addSubview:close];

    _table = [[UITableView alloc] initWithFrame:CGRectZero style:UITableViewStylePlain];
    _table.translatesAutoresizingMaskIntoConstraints = NO;
    _table.backgroundColor = UIColor.clearColor;
    _table.separatorStyle = UITableViewCellSeparatorStyleNone;
    _table.dataSource = self;
    _table.rowHeight = UITableViewAutomaticDimension;
    _table.estimatedRowHeight = 44;
    _table.delegate = self;   // a tap on a photo opens it full screen
    [_table registerClass:UITableViewCell.class forCellReuseIdentifier:@"m"];
    [card addSubview:_table];

    _note = [UILabel new];
    _note.translatesAutoresizingMaskIntoConstraints = NO;
    _note.textColor = [UIColor colorWithWhite:1 alpha:0.6];
    _note.font = [UIFont systemFontOfSize:12];
    _note.textAlignment = NSTextAlignmentCenter;
    _note.text = @"กำลังโหลดข้อความ…";
    [card addSubview:_note];

    _field = [UITextField new];
    _field.translatesAutoresizingMaskIntoConstraints = NO;
    _field.placeholder = @"พิมพ์ข้อความ…";
    _field.textColor = UIColor.whiteColor;
    _field.backgroundColor = [UIColor colorWithWhite:1 alpha:0.08];
    _field.layer.cornerRadius = 10;
    _field.leftView = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 10, 10)];
    _field.leftViewMode = UITextFieldViewModeAlways;
    _field.returnKeyType = UIReturnKeySend;
    _field.delegate = self;
    _field.attributedPlaceholder = [[NSAttributedString alloc] initWithString:@"พิมพ์ข้อความ…"
        attributes:@{NSForegroundColorAttributeName: [UIColor colorWithWhite:1 alpha:0.4]}];
    [card addSubview:_field];

    _photo = [UIButton buttonWithType:UIButtonTypeSystem];
    _photo.translatesAutoresizingMaskIntoConstraints = NO;
    [_photo setTitle:@"📷" forState:UIControlStateNormal];
    _photo.titleLabel.font = [UIFont systemFontOfSize:20];
    _photo.backgroundColor = [UIColor colorWithWhite:1 alpha:0.08];
    _photo.layer.cornerRadius = 10;
    [_photo addTarget:self action:@selector(photoTapped) forControlEvents:UIControlEventTouchUpInside];
    [card addSubview:_photo];

    _send = [UIButton buttonWithType:UIButtonTypeSystem];
    _send.translatesAutoresizingMaskIntoConstraints = NO;
    [_send setTitle:@"ส่ง" forState:UIControlStateNormal];
    [_send setTitleColor:UIColor.blackColor forState:UIControlStateNormal];
    _send.titleLabel.font = [UIFont systemFontOfSize:15 weight:UIFontWeightBold];
    _send.backgroundColor = Lime();
    _send.layer.cornerRadius = 10;
    [_send addTarget:self action:@selector(sendTapped) forControlEvents:UIControlEventTouchUpInside];
    [card addSubview:_send];

    UILayoutGuide* safe = self.view.safeAreaLayoutGuide;
    _bottom = [card.bottomAnchor constraintEqualToAnchor:safe.bottomAnchor constant:-8];
    [NSLayoutConstraint activateConstraints:@[
        [card.topAnchor constraintEqualToAnchor:safe.topAnchor constant:8],
        _bottom,
        [card.centerXAnchor constraintEqualToAnchor:safe.centerXAnchor],
        [card.widthAnchor constraintEqualToAnchor:safe.widthAnchor multiplier:0.7],
        [title.topAnchor constraintEqualToAnchor:card.topAnchor constant:12],
        [title.leadingAnchor constraintEqualToAnchor:card.leadingAnchor constant:16],
        [_online.leadingAnchor constraintEqualToAnchor:title.trailingAnchor constant:12],
        [_online.lastBaselineAnchor constraintEqualToAnchor:title.lastBaselineAnchor],
        [close.centerYAnchor constraintEqualToAnchor:title.centerYAnchor],
        [close.trailingAnchor constraintEqualToAnchor:card.trailingAnchor constant:-16],
        [nameButton.centerYAnchor constraintEqualToAnchor:title.centerYAnchor],
        [nameButton.trailingAnchor constraintEqualToAnchor:close.leadingAnchor constant:-16],
        [_table.topAnchor constraintEqualToAnchor:title.bottomAnchor constant:8],
        [_table.leadingAnchor constraintEqualToAnchor:card.leadingAnchor constant:8],
        [_table.trailingAnchor constraintEqualToAnchor:card.trailingAnchor constant:-8],
        [_note.topAnchor constraintEqualToAnchor:_table.bottomAnchor constant:2],
        [_note.leadingAnchor constraintEqualToAnchor:card.leadingAnchor constant:12],
        [_note.trailingAnchor constraintEqualToAnchor:card.trailingAnchor constant:-12],
        [_field.topAnchor constraintEqualToAnchor:_note.bottomAnchor constant:4],
        [_photo.leadingAnchor constraintEqualToAnchor:card.leadingAnchor constant:12],
        [_photo.centerYAnchor constraintEqualToAnchor:_field.centerYAnchor],
        [_photo.widthAnchor constraintEqualToConstant:44],
        [_photo.heightAnchor constraintEqualToConstant:38],
        [_field.leadingAnchor constraintEqualToAnchor:_photo.trailingAnchor constant:8],
        [_field.bottomAnchor constraintEqualToAnchor:card.bottomAnchor constant:-12],
        [_field.heightAnchor constraintEqualToConstant:38],
        [_send.leadingAnchor constraintEqualToAnchor:_field.trailingAnchor constant:8],
        [_send.trailingAnchor constraintEqualToAnchor:card.trailingAnchor constant:-12],
        [_send.centerYAnchor constraintEqualToAnchor:_field.centerYAnchor],
        [_send.widthAnchor constraintEqualToConstant:64],
        [_send.heightAnchor constraintEqualToConstant:38],
    ]];

    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(keyboardChanged:)
                                               name:UIKeyboardWillChangeFrameNotification object:nil];
}

- (void)viewDidAppear:(BOOL)animated
{
    [super viewDidAppear:animated];
    [self load];
    _timer = [NSTimer scheduledTimerWithTimeInterval:4.0 target:self selector:@selector(load) userInfo:nil repeats:YES];
    if (![NSUserDefaults.standardUserDefaults stringForKey:kNameKey].length) [self askName];
}

- (void)viewWillDisappear:(BOOL)animated
{
    [super viewWillDisappear:animated];
    [_timer invalidate];
    _timer = nil;
}

- (void)closeTapped
{
    [_field resignFirstResponder];
    [self dismissViewControllerAnimated:YES completion:nil];
}

- (void)keyboardChanged:(NSNotification*)n
{
    const CGRect end = [n.userInfo[UIKeyboardFrameEndUserInfoKey] CGRectValue];
    const CGFloat overlap = MAX(0.0, CGRectGetMaxY(self.view.bounds) - [self.view convertRect:end fromView:nil].origin.y
                                     - self.view.safeAreaInsets.bottom);
    _bottom.constant = -8 - overlap;
    [UIView animateWithDuration:0.25 animations:^{ [self.view layoutIfNeeded]; }];
}

- (void)askName
{
    UIAlertController* alert = [UIAlertController alertControllerWithTitle:@"ชื่อในแชท"
        message:@"ตั้งชื่อที่จะให้คนอื่นเห็น (2–20 ตัวอักษร)" preferredStyle:UIAlertControllerStyleAlert];
    [alert addTextFieldWithConfigurationHandler:^(UITextField* f) {
        f.text = [NSUserDefaults.standardUserDefaults stringForKey:kNameKey];
        f.placeholder = @"ชื่อเล่น";
    }];
    __weak UIAlertController* weak = alert;
    [alert addAction:[UIAlertAction actionWithTitle:@"ตกลง" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        NSString* name = [weak.textFields.firstObject.text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
        if (name.length >= 2) [NSUserDefaults.standardUserDefaults setObject:[name substringToIndex:MIN(name.length, (NSUInteger)20)] forKey:kNameKey];
    }]];
    [alert addAction:[UIAlertAction actionWithTitle:@"ยกเลิก" style:UIAlertActionStyleCancel handler:nil]];
    [self presentViewController:alert animated:YES completion:nil];
}

- (void)load
{
    if (_loading) return;
    _loading = true;
    NSURL* url = [NSURL URLWithString:[NSString stringWithFormat:@"%@/chat?after=%lld", _server, _lastId]];
    NSURLSessionConfiguration* cfg = [NSURLSessionConfiguration ephemeralSessionConfiguration];
    cfg.timeoutIntervalForRequest = 8;
    __weak PESChatViewController* weakSelf = self;
    [[[NSURLSession sessionWithConfiguration:cfg] dataTaskWithURL:url
        completionHandler:^(NSData* data, NSURLResponse*, NSError* error) {
        id obj = (data && !error) ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
        dispatch_async(dispatch_get_main_queue(), ^{
            PESChatViewController* s = weakSelf;
            if (!s) return;
            s->_loading = false;
            NSArray* list = [obj isKindOfClass:NSDictionary.class] ? obj[@"messages"] : nil;
            if (![list isKindOfClass:NSArray.class]) {
                if (!s->_messages.count) s->_note.text = @"เชื่อมต่อแชทไม่ได้ ลองใหม่ภายหลัง";
                return;
            }
            id on = obj[@"online"];
            if ([on isKindOfClass:NSNumber.class])
                s->_online.text = [NSString stringWithFormat:@"🟢 ออนไลน์ %ld คน", MAX(1L, (long)[on longValue])];
            for (NSDictionary* m in list) {
                if (![m isKindOfClass:NSDictionary.class]) continue;
                const long long mid = [m[@"id"] longLongValue];
                if (mid <= s->_lastId) continue;
                s->_lastId = mid;
                [s->_messages addObject:m];
            }
            while (s->_messages.count > 200) [s->_messages removeObjectAtIndex:0];
            // Read up to here: the launcher's 💬 badge counts from this id.
            if (s->_lastId > [NSUserDefaults.standardUserDefaults doubleForKey:@"chat_last_seen"])
                [NSUserDefaults.standardUserDefaults setDouble:(double)s->_lastId forKey:@"chat_last_seen"];
            s->_note.text = s->_messages.count ? @"สุภาพกันนะครับ · ข้อความแสดงให้ทุกคนเห็น" : @"ยังไม่มีข้อความ เริ่มทักทายได้เลย";
            if (list.count) {
                [s->_table reloadData];
                if (s->_messages.count)
                    [s->_table scrollToRowAtIndexPath:[NSIndexPath indexPathForRow:s->_messages.count - 1 inSection:0]
                                     atScrollPosition:UITableViewScrollPositionBottom animated:YES];
            }
        });
    }] resume];
}

- (BOOL)textFieldShouldReturn:(UITextField*)textField
{
    [self sendTapped];
    return NO;
}

- (void)sendTapped
{
    NSString* name = [NSUserDefaults.standardUserDefaults stringForKey:kNameKey];
    if (name.length < 2) { [self askName]; return; }
    NSString* text = [_field.text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if (!text.length) return;
    if (text.length > 200) text = [text substringToIndex:200];
    [self post:@{@"device": _device ?: @"", @"name": name, @"text": text}];
}

- (void)photoTapped
{
    if ([NSUserDefaults.standardUserDefaults stringForKey:kNameKey].length < 2) { [self askName]; return; }
    if (![UIImagePickerController isSourceTypeAvailable:UIImagePickerControllerSourceTypePhotoLibrary]) return;
    UIImagePickerController* picker = [UIImagePickerController new];
    picker.sourceType = UIImagePickerControllerSourceTypePhotoLibrary;
    picker.delegate = self;
    [self presentViewController:picker animated:YES completion:nil];
}

- (void)imagePickerControllerDidCancel:(UIImagePickerController*)picker
{
    [picker dismissViewControllerAnimated:YES completion:nil];
}

- (void)imagePickerController:(UIImagePickerController*)picker didFinishPickingMediaWithInfo:(NSDictionary<UIImagePickerControllerInfoKey, id>*)info
{
    UIImage* image = info[UIImagePickerControllerOriginalImage];
    [picker dismissViewControllerAnimated:YES completion:nil];
    if (!image) return;
    NSString* name = [NSUserDefaults.standardUserDefaults stringForKey:kNameKey];
    NSString* text = [_field.text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if (text.length > 200) text = [text substringToIndex:200];
    _note.text = @"กำลังส่งรูป…";
    _send.enabled = NO;
    _photo.enabled = NO;
    NSString* device = _device ?: @"";
    __weak PESChatViewController* weakSelf = self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSData* jpg = ChatJPEG(image, 800, 250 * 1024);
        dispatch_async(dispatch_get_main_queue(), ^{
            PESChatViewController* s = weakSelf;
            if (!s) return;
            if (!jpg) { s->_send.enabled = YES; s->_photo.enabled = YES; s->_note.text = @"รูปใหญ่เกินไป ลองรูปอื่น"; return; }
            [s post:@{@"device": device, @"name": name ?: @"", @"text": text ?: @"",
                      @"image": [jpg base64EncodedStringWithOptions:0]}];
        });
    });
}

- (void)post:(NSDictionary*)body
{
    _send.enabled = NO;
    _photo.enabled = NO;
    NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:[_server stringByAppendingString:@"/chat"]]];
    req.HTTPMethod = @"POST";
    req.timeoutInterval = body[@"image"] ? 30 : 8;
    [req setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
    req.HTTPBody = [NSJSONSerialization dataWithJSONObject:body options:0 error:nil];
    __weak PESChatViewController* weakSelf = self;
    [[NSURLSession.sharedSession dataTaskWithRequest:req completionHandler:^(NSData* data, NSURLResponse*, NSError* error) {
        id obj = (data && !error) ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
        dispatch_async(dispatch_get_main_queue(), ^{
            PESChatViewController* s = weakSelf;
            if (!s) return;
            s->_send.enabled = YES;
            s->_photo.enabled = YES;
            const BOOL ok = [obj isKindOfClass:NSDictionary.class] && [obj[@"ok"] boolValue];
            if (ok) { s->_field.text = @""; [s load]; return; }
            NSString* reason = [obj isKindOfClass:NSDictionary.class] ? obj[@"reason"] : nil;
            if ([reason isEqual:@"slow"]) s->_note.text = @"ส่งถี่เกินไป รอสักครู่แล้วส่งใหม่";
            else if ([reason isEqual:@"slow_image"]) s->_note.text = @"ส่งรูปได้ทุก 30 วินาที รอสักครู่นะครับ";
            else if ([reason isEqual:@"big"]) s->_note.text = @"รูปใหญ่เกินไป ลองรูปอื่น";
            else if ([reason isEqual:@"banned"]) s->_note.text = @"เครื่องนี้ถูกปิดการส่งข้อความ";
            else s->_note.text = @"ส่งไม่สำเร็จ ลองใหม่อีกครั้ง";
        });
    }] resume];
}

- (NSInteger)tableView:(UITableView*)tableView numberOfRowsInSection:(NSInteger)section { return _messages.count; }

- (UITableViewCell*)tableView:(UITableView*)tableView cellForRowAtIndexPath:(NSIndexPath*)indexPath
{
    UITableViewCell* cell = [tableView dequeueReusableCellWithIdentifier:@"m" forIndexPath:indexPath];
    cell.backgroundColor = UIColor.clearColor;
    NSDictionary* m = _messages[indexPath.row];
    NSString* name = [m[@"name"] isKindOfClass:NSString.class] ? m[@"name"] : @"?";
    NSString* text = [m[@"text"] isKindOfClass:NSString.class] ? m[@"text"] : @"";
    NSDateFormatter* f = [NSDateFormatter new];
    f.dateFormat = @"HH:mm";
    NSString* time = [f stringFromDate:[NSDate dateWithTimeIntervalSince1970:[m[@"at"] doubleValue] / 1000.0]];
    NSMutableAttributedString* s = [[NSMutableAttributedString alloc] initWithString:[NSString stringWithFormat:@"%@  ", name]
        attributes:@{NSForegroundColorAttributeName: Lime(), NSFontAttributeName: [UIFont systemFontOfSize:14 weight:UIFontWeightBold]}];
    [s appendAttributedString:[[NSAttributedString alloc] initWithString:[NSString stringWithFormat:@"%@\n", time]
        attributes:@{NSForegroundColorAttributeName: [UIColor colorWithWhite:1 alpha:0.4], NSFontAttributeName: [UIFont systemFontOfSize:11]}]];
    NSDictionary* body = @{NSForegroundColorAttributeName: UIColor.whiteColor, NSFontAttributeName: [UIFont systemFontOfSize:15]};
    NSNumber* imageId = [self imageIdOf:m];
    if (imageId) {
        UIImage* img = [_images objectForKey:imageId];
        if (img) {
            NSTextAttachment* a = [NSTextAttachment new];
            a.image = img;
            const CGFloat k = MIN(1.0, MIN(220.0 / MAX(1.0, img.size.width), 160.0 / MAX(1.0, img.size.height)));
            a.bounds = CGRectMake(0, 0, floor(img.size.width * k), floor(img.size.height * k));
            [s appendAttributedString:[NSAttributedString attributedStringWithAttachment:a]];
        } else {
            [s appendAttributedString:[[NSAttributedString alloc] initWithString:@"📷 กำลังโหลดรูป…" attributes:body]];
            [self loadImage:imageId];
        }
        if (text.length) [s appendAttributedString:[[NSAttributedString alloc] initWithString:@"\n" attributes:body]];
    }
    [s appendAttributedString:[[NSAttributedString alloc] initWithString:text attributes:body]];
    cell.textLabel.attributedText = s;
    cell.selectionStyle = UITableViewCellSelectionStyleNone;
    cell.textLabel.numberOfLines = 0;
    return cell;
}

- (NSNumber*)imageIdOf:(NSDictionary*)m
{
    id v = m[@"image"];
    return ([v isKindOfClass:NSNumber.class] && [v longLongValue] > 0) ? v : nil;
}

- (void)loadImage:(NSNumber*)imageId
{
    if ([_imageLoading containsObject:imageId]) return;
    [_imageLoading addObject:imageId];
    NSURL* url = [NSURL URLWithString:[NSString stringWithFormat:@"%@/chat/img?id=%lld", _server, imageId.longLongValue]];
    __weak PESChatViewController* weakSelf = self;
    [[NSURLSession.sharedSession dataTaskWithURL:url completionHandler:^(NSData* data, NSURLResponse* resp, NSError* error) {
        UIImage* img = (data && !error && [(NSHTTPURLResponse*)resp statusCode] == 200) ? [UIImage imageWithData:data] : nil;
        dispatch_async(dispatch_get_main_queue(), ^{
            PESChatViewController* s = weakSelf;
            if (!s || !img) return;   // left in _imageLoading on failure so it isn't fetched every redraw
            [s->_images setObject:img forKey:imageId];
            [s->_imageLoading removeObject:imageId];
            for (NSIndexPath* ip in s->_table.indexPathsForVisibleRows) {
                if (ip.row < (NSInteger)s->_messages.count && [[s imageIdOf:s->_messages[ip.row]] isEqual:imageId])
                    [s->_table reloadRowsAtIndexPaths:@[ip] withRowAnimation:UITableViewRowAnimationNone];
            }
        });
    }] resume];
}

- (void)tableView:(UITableView*)tableView didSelectRowAtIndexPath:(NSIndexPath*)indexPath
{
    [tableView deselectRowAtIndexPath:indexPath animated:NO];
    NSNumber* imageId = [self imageIdOf:_messages[indexPath.row]];
    UIImage* img = imageId ? [_images objectForKey:imageId] : nil;
    if (!img) return;
    PESChatPhotoViewController* vc = [PESChatPhotoViewController new];
    vc.image = img;
    vc.modalPresentationStyle = UIModalPresentationOverFullScreen;
    vc.modalTransitionStyle = UIModalTransitionStyleCrossDissolve;
    [self presentViewController:vc animated:YES completion:nil];
}

- (void)dealloc
{
    [NSNotificationCenter.defaultCenter removeObserver:self];
}
@end
