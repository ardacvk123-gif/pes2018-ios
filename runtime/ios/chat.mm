// The launcher's chat room (chat.h). Messages come from the stats worker:
//   GET  /chat?after=<id>  -> { messages: [{ id, name, text, at }] }  (the last 60 when after=0)
//   POST /chat { device, name, text } -> { ok, reason? }
// The list is polled every 4 s while the room is open. Nicknames are the player's
// own choice, kept on the phone; the worker keeps the device id only to block
// a spammer (chat_bans) and to hold each device to one message every 3 s.
#import "chat.h"

namespace
{
    UIColor* Lime() { return [UIColor colorWithRed:0.776 green:1.0 blue:0.239 alpha:1]; }
    NSString* const kNameKey = @"chat_name";
}

@implementation PESChatViewController
{
    NSString* _server;
    NSString* _device;
    NSMutableArray<NSDictionary*>* _messages;
    long long _lastId;
    UITableView* _table;
    UITextField* _field;
    UIButton* _send;
    UILabel* _note;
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
    _table.allowsSelection = NO;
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
        [_field.leadingAnchor constraintEqualToAnchor:card.leadingAnchor constant:12],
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
            for (NSDictionary* m in list) {
                if (![m isKindOfClass:NSDictionary.class]) continue;
                const long long mid = [m[@"id"] longLongValue];
                if (mid <= s->_lastId) continue;
                s->_lastId = mid;
                [s->_messages addObject:m];
            }
            while (s->_messages.count > 200) [s->_messages removeObjectAtIndex:0];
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
    _send.enabled = NO;
    NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:[_server stringByAppendingString:@"/chat"]]];
    req.HTTPMethod = @"POST";
    req.timeoutInterval = 8;
    [req setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
    req.HTTPBody = [NSJSONSerialization dataWithJSONObject:@{@"device": _device ?: @"", @"name": name, @"text": text} options:0 error:nil];
    __weak PESChatViewController* weakSelf = self;
    [[NSURLSession.sharedSession dataTaskWithRequest:req completionHandler:^(NSData* data, NSURLResponse*, NSError* error) {
        id obj = (data && !error) ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
        dispatch_async(dispatch_get_main_queue(), ^{
            PESChatViewController* s = weakSelf;
            if (!s) return;
            s->_send.enabled = YES;
            const BOOL ok = [obj isKindOfClass:NSDictionary.class] && [obj[@"ok"] boolValue];
            if (ok) { s->_field.text = @""; [s load]; return; }
            NSString* reason = [obj isKindOfClass:NSDictionary.class] ? obj[@"reason"] : nil;
            if ([reason isEqual:@"slow"]) s->_note.text = @"ส่งถี่เกินไป รอสักครู่แล้วส่งใหม่";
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
    [s appendAttributedString:[[NSAttributedString alloc] initWithString:text
        attributes:@{NSForegroundColorAttributeName: UIColor.whiteColor, NSFontAttributeName: [UIFont systemFontOfSize:15]}]];
    cell.textLabel.attributedText = s;
    cell.textLabel.numberOfLines = 0;
    return cell;
}

- (void)dealloc
{
    [NSNotificationCenter.defaultCenter removeObserver:self];
}
@end
