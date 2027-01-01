// The app: one web view as large as the screen, over the page that the app itself serves.
#import <UIKit/UIKit.h>
#import <WebKit/WebKit.h>
#include "page.h"

@interface App : UIResponder <UIApplicationDelegate, WKNavigationDelegate>
@property(nonatomic, strong) UIWindow* window;
@property(nonatomic, strong) WKWebView* view;
@property(nonatomic, strong) NSURL* address;
@end

@implementation App

- (BOOL)application:(UIApplication*)application didFinishLaunchingWithOptions:(NSDictionary*)options {
    WKWebViewConfiguration* how = [WKWebViewConfiguration new];
#if __IPHONE_OS_VERSION_MAX_ALLOWED >= 170000
    // A page that is covered goes on with what it does; the system decides about an app that is away.
    if (@available(iOS 17.0, *))
        how.preferences.inactiveSchedulingPolicy = WKInactiveSchedulingPolicyNone;
#endif
    self.view = [[WKWebView alloc] initWithFrame:UIScreen.mainScreen.bounds configuration:how];
    self.view.navigationDelegate = self;
    self.view.scrollView.scrollEnabled = NO;
    self.view.scrollView.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever;
#if __IPHONE_OS_VERSION_MAX_ALLOWED >= 160400
    if (@available(iOS 16.4, *))
        self.view.inspectable = YES;
#endif

    UIViewController* controller = [UIViewController new];
    controller.view = self.view;
    self.window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.window.rootViewController = controller;
    [self.window makeKeyAndVisible];

    NSString* directory = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"page"];
    const char* why = nullptr;
    const char* address = page_begin(directory.fileSystemRepresentation, &why);
    if (address) {
        self.address = [NSURL URLWithString:@(address)];
        [self load];
    } else {
        NSString* text = [NSString stringWithFormat:@"<meta name=viewport content='width=device-width'>%s", why];
        [self.view loadHTMLString:text baseURL:nil];
    }
    return YES;
}

- (void)load {
    [self.view loadRequest:[NSURLRequest requestWithURL:self.address]];
}

- (void)applicationWillEnterForeground:(UIApplication*)application {
    page_renew();
}

// The system ended the page's process, for its memory say. The volume is whole; what ran is over.
- (void)webViewWebContentProcessDidTerminate:(WKWebView*)view {
    [self load];
}

@end

int main(int count, char* given[]) {
    @autoreleasepool {
        return UIApplicationMain(count, given, nil, NSStringFromClass(App.class));
    }
}
