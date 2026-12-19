#pragma once
// The launcher's chat room: players type to each other through the stats
// worker (tools/stats-worker, GET/POST /chat). Opened from the floating 💬.
#import <UIKit/UIKit.h>

@interface PESChatViewController : UIViewController <UITableViewDataSource, UITableViewDelegate, UITextFieldDelegate,
                                                 UIImagePickerControllerDelegate, UINavigationControllerDelegate>
// The worker's address without a trailing slash, and this device's id (32 hex).
- (instancetype)initWithServer:(NSString*)server device:(NSString*)device;
@end
