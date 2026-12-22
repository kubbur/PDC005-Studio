// The web view is a local presentation layer. Only native code can approve a write.
#ifdef CROSS_BUILD
#include "macos.h"
#else
#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <dispatch/dispatch.h>
#endif
#include <stdio.h>
#include <string.h>
#include "device.h"
#include "confirmation.h"
#include "library.h"
#include <stdlib.h>

static ProfileBook book;
static NSString *profileText(const ProfileBook *data){
    if(!data || !data->ready || data->size>BOOK_LIMIT)return nil;
    char *hex=malloc(2*data->size+1);
    if(!hex)return nil;
    book_hex(data,hex);
    NSString *text=[NSString stringWithUTF8String:hex];
    free(hex);
    return text;
}

static NSString *hexString(const uint8_t *bytes, size_t length) {
    char hex[CAPS*2+1]={0};
    if(length>CAPS) return @"";
    for(size_t i=0;i<length;i++) snprintf(hex+2*i,3,"%02x",bytes[i]);
    return [NSString stringWithUTF8String:hex];
}
static NSString *describe(Profile p) {
    NSString *amp=p.ma ? [NSString stringWithFormat:@"%.2f A requested",p.ma/1000.0] : @"automatic current";
    return [NSString stringWithFormat:@"%.2f V · %@ · %@\nE-Mark %@ · EPR %@",p.mv/1000.0,
        p.mode>=2?@"fixed":@"custom",amp,p.emark?@"on":@"off",p.epr?@"on":@"off"];
}
static NSMenu *makeMenu(NSMenu *bar,NSString *name) {
    NSMenuItem *item=[bar addItemWithTitle:name action:NULL keyEquivalent:@""];
    NSMenu *menu=[[NSMenu alloc] initWithTitle:name];
    item.submenu=menu;
    return menu;
}
@interface Studio:NSObject<NSApplicationDelegate,NSWindowDelegate,WKScriptMessageHandler,WKNavigationDelegate> {
    NSWindow *window;
    WKWebView *view;
    NSButton *confirm;
    NSAlert *sheet;
    NSString *previous;
    BOOL active,have,sim,checkedByUser;
    int lastState;
    ProgramStage currentStep;
    BOOL programming,transferring;
    uint64_t unit;
    unsigned generation;
    Snapshot snapshot;
}
- (void)progressStep:(ProgramStage)step;
@end
// Only deliver events to the UI on the main queue. The USB worker never
// waits for a repaint and never sleeps for a progress animation.
static void forwardStep(void *context,ProgramStage stage) {
    Studio *delegate=(__bridge Studio *)context;
    dispatch_async(dispatch_get_main_queue(),^{[delegate progressStep:stage];});
}
@implementation Studio
- (void)emit:(NSString *)event {
    [view evaluateJavaScript:[NSString stringWithFormat:@"window.studio && window.studio(%@)",event]
           completionHandler:nil];
}
- (void)progressStep:(ProgramStage)step {
    if(!active || !programming || step<=currentStep || step>STAGE_VERIFY)return;
    currentStep=step;
    [self emit:[NSString stringWithFormat:@"{kind:'progress',step:%d}",(int)step]];
}
- (void)sendBook:(BookResult)result saved:(BOOL)saved {
    // Only hexadecimal data crosses into the script evaluator.
    NSString *coded=result==BOOK_OK?profileText(&book):nil;
    if(!coded && result==BOOK_OK)result=BOOK_IO;
    [self emit:[NSString stringWithFormat:
      @"{kind:'book',status:%d,saved:%d,data:'%@'}",(int)result,(int)saved,coded?:@""]];
}
- (void)finishTransfer:(BookResult)status preview:(NSString *)text {
    transferring=NO;active=NO;
    [self emit:[NSString stringWithFormat:@"{kind:'transfer',status:%d,data:'%@'}",
                (int)status,text?:@""]];
}
- (void)transferAtURL:(NSURL *)url exportText:(NSString *)outgoing {
    if(!url || !url.isFileURL){[self finishTransfer:BOOK_IO preview:nil];return;}
    dispatch_async(dispatch_get_global_queue(0,0),^{
        @autoreleasepool {
            BookResult status=BOOK_IO;
            NSString *preview=nil;
            @try {
                const char *path=url.fileSystemRepresentation;
                if(outgoing){
                    status=share_write(path,outgoing.UTF8String);
                }else{
                    ProfileBook *tmp=malloc(sizeof *tmp);
                    if(tmp){
                        status=share_read(tmp,path);
                        if(status==BOOK_OK){
                            preview=profileText(tmp);
                            if(!preview)status=BOOK_IO;
                        }
                        free(tmp);
                    }
                }
            } @catch (...) {status=BOOK_IO;preview=nil;}
            dispatch_async(dispatch_get_main_queue(),^{
                [self finishTransfer:status preview:preview];
            });
        }
    });
}
- (void)chooseProfileFile:(NSString *)outgoing {
    // No path can be supplied by a script or by the contents of a profile.
    active=YES;transferring=YES;
    @try {
        NSSavePanel *panel;
        if(outgoing){
            panel=[NSSavePanel savePanel];
            panel.nameFieldStringValue=@"PDC005-Profiles.json";
            panel.message=@"Export selected profiles to a new JSON file. Choose an unused name.";
            panel.prompt=@"Export";
        }else{
            NSOpenPanel *open=[NSOpenPanel openPanel];
            open.canChooseFiles=YES;open.canChooseDirectories=NO;open.allowsMultipleSelection=NO;
            panel=open;
            panel.message=@"Choose a PDC005 Studio JSON file. Review the profiles before importing.";
            panel.prompt=@"Preview";
        }
        UTType *json=[UTType typeWithIdentifier:@"public.json"];
        if(!panel||!json){[self finishTransfer:BOOK_IO preview:nil];return;}
        panel.allowedContentTypes=[NSArray arrayWithObject:json];
        panel.allowsOtherFileTypes=NO;
        [panel beginSheetModalForWindow:window completionHandler:^(NSModalResponse response){
            @try {
                if(response!=NSModalResponseOK){[self finishTransfer:BOOK_CANCEL preview:nil];return;}
                [self transferAtURL:panel.URL exportText:outgoing];
            } @catch (...) {[self finishTransfer:BOOK_IO preview:nil];}
        }];
    } @catch (...) {[self finishTransfer:BOOK_IO preview:nil];}
}
- (void)presence:(NSTimer *)timer {
    if(active || sim) return;
    uint64_t idNow=0;
    int state=probe(&idNow);
    if(lastState==state && unit==idNow && timer) return;
    have=NO;
    generation++;
    previous=nil;
    lastState=state;
    unit=idNow;
    [self emit:[NSString stringWithFormat:@"{kind:'presence',state:%d}",state]];
}
- (void)error:(NSString *)msg risk:(BOOL)risk {
    have=NO;
    generation++;
    NSString *safe=[[[msg stringByReplacingOccurrencesOfString:@"\\" withString:@"\\\\"]
        stringByReplacingOccurrencesOfString:@"'" withString:@"\\'"]
        stringByReplacingOccurrencesOfString:@"\n" withString:@"\\n"];
    [self emit:[NSString stringWithFormat:@"{kind:'error',message:'%@',risk:%d}",safe,(int)risk]];
}
- (void)complete:(Snapshot)s writing:(BOOL)writing {
    if(writing && snapshot.kind==SAVED) previous=hexString(snapshot.config,REC);
    snapshot=s;
    have=s.kind!=INVALID;
    generation++;
    [self emit:[NSString stringWithFormat:
        @"{kind:'read',generation:%u,config:'%@',cache:'%@',status:%d,cacheOK:%d,verified:%d,previous:'%@'}",
        generation,hexString(s.config,REC),hexString(s.cache,CAPS),(int)s.kind,
        (int)s.cache_ok,(int)writing,previous?:@""]];
}
- (void)perform:(BOOL)writing profile:(Profile)p {
    active=YES;
    programming=writing;currentStep=0;
    const Snapshot old=snapshot;
    const uint64_t savedUnit=unit;
    [self emit:writing ? @"{kind:'busy',writing:true}" : @"{kind:'busy',writing:false}"];
    dispatch_async(dispatch_get_global_queue(0,0),^{
        @autoreleasepool {
            char error[240]={0};
            Snapshot result={0};
            bool risk=false;
            Progress stream={forwardStep,(__bridge void *)self};
            bool ok=operate(savedUnit,&old,writing?&p:NULL,&result,&risk,error,stream);
            NSString *why=[NSString stringWithUTF8String:error];
            dispatch_async(dispatch_get_main_queue(),^{
                self->active=NO;
                self->programming=NO;
                if(ok) [self complete:result writing:writing];
                else [self error:why risk:risk];
            });
        }
    });
}
- (void)checked:(NSButton *)check {
    checkedByUser=(check.state==NSControlStateValueOn);
    confirm.enabled=checkedByUser;
}
- (void)showReview:(Profile)p old:(Profile)old blank:(BOOL)blank test:(BOOL)test {
    const unsigned ticket=generation;
    const uint64_t attachment=unit;
    active=YES;
    checkedByUser=NO;
    sheet=[NSAlert new];
    sheet.alertStyle=(!test && p.mv>20000)?NSAlertStyleCritical:NSAlertStyleWarning;
    BOOL currentOnly=!blank && old.mv==p.mv && old.emark==p.emark && old.epr==p.epr &&
                     (old.mode&2)==(p.mode&2) && old.ma!=p.ma;
    NSString *action=[NSString stringWithFormat:@"Write %.2f V",p.mv/1000.0];
    if(currentOnly) action=p.ma?[NSString stringWithFormat:@"Save %.2f A",p.ma/1000.0]:@"Save Auto";
    NSString *title=currentOnly ? @"Change the current request?" :
        [NSString stringWithFormat:@"Write %.2f V to this PDC005?",p.mv/1000.0];
    sheet.messageText=test?@"Test the confirmation button":title;
    NSString *now=blank?@"Blank · No saved profile":describe(old);
    NSString *warning=p.mv>20000?@"Extended range. Check the voltage rating of the equipment and the entire connection.\n\n":@"";
    NSString *current=p.ma?@"If the power bank cannot supply this current at the target voltage, output may fall back to 5 V. Some sources ignore the request.\n\n":@"";
    sheet.informativeText=test?
        @"This checks the same confirmation controls as a real write. It sends no USB commands and leaves the cable unchanged.":
        [NSString stringWithFormat:
        @"Saved\n%@\n\nNew\n%@\n\n%@%@This erases and rewrites the settings page. Keep USB connected until verification finishes. Check the output with a meter before connecting equipment.",now,describe(p),warning,current];
    [sheet addButtonWithTitle:@"Cancel"];
    confirm=[sheet addButtonWithTitle:test?@"Run Test":action];
    confirm.hasDestructiveAction=!test;
    confirm.enabled=NO;
    NSString *label=test?@"I understand this is a test":@"The barrel plug is disconnected";
    NSButton *box=[NSButton checkboxWithTitle:label target:self action:@selector(checked:)];
    box.frame=NSMakeRect(0,0,290,26);
    sheet.accessoryView=box;
    [sheet beginSheetModalForWindow:window completionHandler:^(NSModalResponse answer){
        BOOL valid=self->have && !self->sim && attachment && self->unit==attachment && self->generation==ticket;
        ReviewResult result=REVIEW_REJECTED;
        @try {
            result=review_result(test,answer==NSAlertSecondButtonReturn,self->checkedByUser,
                                 box.state==NSControlStateValueOn,valid);
        } @catch (...) {
            // Never begin USB work when a control cannot be queried.
            result=REVIEW_REJECTED;
        }
        self->sheet=nil;
        self->confirm=nil;
        self->checkedByUser=NO;
        self->active=NO;
        if(test) {
            [self emit:result==REVIEW_TESTED?@"{kind:'testPassed'}":@"{kind:'testCancelled'}"];
            return;
        }
        if(result==REVIEW_APPROVED) [self perform:YES profile:p];
        else if(result==REVIEW_CANCELLED) [self emit:@"{kind:'cancel'}"];
        else [self error:@"Write blocked. Confirmation or cable state changed. Read the cable again." risk:NO];
    }];
}
- (void)safeReview:(Profile)p old:(Profile)old blank:(BOOL)blank test:(BOOL)test {
    @try {
        [self showReview:p old:old blank:blank test:test];
    } @catch (...) {
        active=NO;checkedByUser=NO;confirm=nil;sheet=nil;
        if(test)[self emit:@"{kind:'testCancelled'}"];
        else [self error:@"Confirmation failed. No write started." risk:NO];
    }
}
- (void)testConfirmation:(id)sender {
    if(active) return;
    [self emit:@"{kind:'testStart'}"];
    [self safeReview:(Profile){2,0,0,5000,0} old:(Profile){2,0,0,5000,0} blank:NO test:YES];
}
- (void)review:(Profile)p {
    Profile old;
    uint8_t raw[REC];
    RecordKind kind=pdc_decode(snapshot.config,&old);
    if(kind==INVALID || !pdc_encode(p,raw) || !memcmp(raw,snapshot.config,REC)) {
        [self error:@"No valid change. Read the cable again." risk:NO];
        return;
    }
    [self safeReview:p old:old blank:kind==BLANK test:NO];
}
- (void)userContentController:(WKUserContentController *)controller didReceiveScriptMessage:(WKScriptMessage *)message {
    if(!message.frameInfo.isMainFrame || ![message.body isKindOfClass:[NSString class]]) return;
    NSString *cmd=message.body;
    if([cmd isEqualToString:@"ready"]){
        [self sendBook:book_load(&book,getenv("HOME")) saved:NO];
    }
    if([cmd isEqualToString:@"share/import"]||[cmd hasPrefix:@"share/export/"]){
        if(active || !book.ready){
            [self emit:@"{kind:'transfer',status:1,data:''}"];return;
        }
        if([cmd isEqualToString:@"share/import"]){
            [self chooseProfileFile:nil];return;
        }
        if(cmd.length>13 && cmd.length<=13+BOOK_LIMIT*2u){
            NSString *text=[cmd substringFromIndex:13];
            const char *h=text.UTF8String;
            if(h && strlen(h)==text.length){
                [self chooseProfileFile:text];return;
            }
        }
        [self emit:@"{kind:'transfer',status:3,data:''}"];return;
    }
    if([cmd hasPrefix:@"profiles/"]) {
        BookResult rc=BOOK_FORMAT;
        if(!active && cmd.length<=BOOK_LIMIT*2u+9){
            NSString *data=[cmd substringFromIndex:9];
            const char *h=data.UTF8String;
            if(h && strlen(h)==data.length)rc=book_save(&book,getenv("HOME"),h);
        }
        [self sendBook:rc saved:YES];return;
    }
    if(active) {
        if([cmd isEqualToString:@"ready"]) {
            [self emit:[NSString stringWithFormat:@"{kind:'presence',state:%d}",lastState]];
            if(transferring)return;
            if(programming) {
                [self emit:@"{kind:'busy',writing:true}"];
                [self emit:[NSString stringWithFormat:@"{kind:'progress',step:%d}",(int)currentStep]];
            } else [self emit:@"{kind:'busy',writing:false}"];
        }
        return;
    }
    if([cmd isEqualToString:@"ready"] || [cmd isEqualToString:@"exitDemo"]) {
        sim=NO;
        [self presence:nil];
    } else if([cmd isEqualToString:@"demo"]) {
        sim=YES;
        unit=0; have=NO; previous=nil; generation++;
        [self emit:@"{kind:'demo'}"];
    } else if([cmd hasPrefix:@"copy/"] && cmd.length<=8192) {
        NSPasteboard *pb=[NSPasteboard generalPasteboard];
        [pb clearContents];
        BOOL copied=[pb setString:[cmd substringFromIndex:5] forType:@"public.utf8-plain-text"];
        [self emit:copied?@"{kind:'copied'}":@"{kind:'copyError'}"];
    } else if(sim) {
        return;
    } else if([cmd isEqualToString:@"read"]) {
        uint64_t attached=0;
        if(probe(&attached)!=FOUND || attached!=unit) { [self presence:nil]; return; }
        [self perform:NO profile:(Profile){0}];
    } else if([cmd hasPrefix:@"review/"]) {
        Profile p={0};
        unsigned g=0;
        const char *raw=cmd.UTF8String;
        char canon[96];
        if(!have || !unit || !raw || cmd.length>=sizeof canon ||
           sscanf(raw,"review/%9u/%1d/%1d/%1d/%5d/%4d",&g,&p.mode,&p.emark,&p.epr,&p.mv,&p.ma)!=6 || g!=generation) {
            [self error:@"Read the cable before reviewing changes." risk:NO]; return;
        }
        snprintf(canon,sizeof canon,"review/%u/%d/%d/%d/%d/%d",g,p.mode,p.emark,p.epr,p.mv,p.ma);
        if(strcmp(canon,raw) || strlen(raw)!=cmd.length || !pdc_valid(p)) {
            [self error:@"Invalid profile. Read the cable again." risk:NO]; return;
        }
        [self review:p];
    }
}
- (void)webView:(WKWebView *)web decidePolicyForNavigationAction:(WKNavigationAction *)action
    decisionHandler:(void (^)(WKNavigationActionPolicy))decisionHandler {
    NSString *url=action.request.URL.absoluteString;
    BOOL local=(!url || [url isEqualToString:@"about:blank"] || [url hasPrefix:@"applewebdata:"]);
    decisionHandler(local ? WKNavigationActionPolicyAllow : WKNavigationActionPolicyCancel);
}
- (void)webViewWebContentProcessDidTerminate:(WKWebView *)web {
    [self loadInterface];
}
- (void)loadInterface {
    NSString *path=[[NSBundle mainBundle] pathForResource:@"Studio" ofType:@"html"];
    NSString *html=path?[NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:NULL]:nil;
    [view loadHTMLString:html?:@"<p>Interface missing. Unzip the complete app again.</p>" baseURL:nil];
}
- (void)refresh:(id)sender { if(!active && !sim) [self emit:@"{kind:'requestRead'}"]; }
- (void)showDetails:(id)sender { if(!active) [self emit:@"{kind:'details'}"]; }
- (void)importProfiles:(id)sender { if(!active) [self emit:@"{kind:'requestImport'}"]; }
- (void)exportProfiles:(id)sender { if(!active) [self emit:@"{kind:'requestExport'}"]; }
- (void)applicationDidFinishLaunching:(NSNotification *)note {
    lastState=-1;
    NSApplication *app=[NSApplication sharedApplication];
    NSMenu *bar=[NSMenu new],*file=makeMenu(bar,@"PDC005 Studio");
    [file addItemWithTitle:@"About PDC005 Studio" action:@selector(orderFrontStandardAboutPanel:) keyEquivalent:@""];
    [file addItem:[NSMenuItem separatorItem]];
    [file addItemWithTitle:@"Hide PDC005 Studio" action:@selector(hide:) keyEquivalent:@"h"];
    [file addItemWithTitle:@"Quit PDC005 Studio" action:@selector(terminate:) keyEquivalent:@"q"];
    NSMenu *cable=makeMenu(bar,@"Cable");
    [cable addItemWithTitle:@"Read Cable" action:@selector(refresh:) keyEquivalent:@"r"].target=self;
    [cable addItemWithTitle:@"Details" action:@selector(showDetails:) keyEquivalent:@"i"].target=self;
    [cable addItemWithTitle:@"Test Confirmation…" action:@selector(testConfirmation:) keyEquivalent:@""].target=self;
    [cable addItem:[NSMenuItem separatorItem]];
    [cable addItemWithTitle:@"Close" action:@selector(performClose:) keyEquivalent:@"w"];
    NSMenu *profilesMenu=makeMenu(bar,@"Profiles");
    [profilesMenu addItemWithTitle:@"Import Profiles…" action:@selector(importProfiles:) keyEquivalent:@""].target=self;
    [profilesMenu addItemWithTitle:@"Export Profiles…" action:@selector(exportProfiles:) keyEquivalent:@""].target=self;
    NSMenu *edit=makeMenu(bar,@"Edit");
    [edit addItemWithTitle:@"Undo" action:@selector(undo:) keyEquivalent:@"z"];
    [edit addItemWithTitle:@"Cut" action:@selector(cut:) keyEquivalent:@"x"];
    [edit addItemWithTitle:@"Copy" action:@selector(copy:) keyEquivalent:@"c"];
    [edit addItemWithTitle:@"Paste" action:@selector(paste:) keyEquivalent:@"v"];
    [edit addItemWithTitle:@"Select All" action:@selector(selectAll:) keyEquivalent:@"a"];
    app.mainMenu=bar;
    WKWebViewConfiguration *config=[WKWebViewConfiguration new];
    config.websiteDataStore=[WKWebsiteDataStore nonPersistentDataStore];
    [config.userContentController addScriptMessageHandler:self name:@"cable"];
    NSRect bounds=NSMakeRect(0,0,1100,688);
    window=[[NSWindow alloc] initWithContentRect:bounds
        styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable|NSWindowStyleMaskResizable
        backing:NSBackingStoreBuffered defer:NO];
    window.title=@"PDC005 Studio 1.2.0";
    window.contentMinSize=NSMakeSize(800,574);
    window.releasedWhenClosed=NO;
    window.delegate=self;
    view=[[WKWebView alloc] initWithFrame:bounds configuration:config];
    view.navigationDelegate=self;
    window.contentView=view;
    [self loadInterface];
    [window center];
    [window makeKeyAndOrderFront:nil];
    [app activateIgnoringOtherApps:YES];
    [NSTimer scheduledTimerWithTimeInterval:1.25 target:self selector:@selector(presence:) userInfo:nil repeats:YES];
}
- (BOOL)windowShouldClose:(NSWindow *)sender { return !active; }
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app { return YES; }
- (NSUInteger)applicationShouldTerminate:(NSApplication *)sender { return active?0:1; }
@end
int main(void) {
    @autoreleasepool {
        NSApplication *app=[NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        __attribute__((objc_precise_lifetime)) Studio *studio=[Studio new];
        app.delegate=studio;
        [app run];
    }
    return 0;
}
