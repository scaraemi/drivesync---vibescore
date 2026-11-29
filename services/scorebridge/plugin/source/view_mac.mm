// The editor on macOS: a small panel; the score opens in MuseScore's own window, brought to the front when the
// panel opens and hidden when it closes (macOS does not let one app's window live inside another's).
#import <Cocoa/Cocoa.h>

#include "config.h"
#include "controller.h"

#include "public.sdk/source/common/pluginview.h"

#include <algorithm>
#include <cstring>
#include <string>

using namespace Steinberg;

@interface ScoreBridgePanel_v1 : NSView
@property (nonatomic, assign) scorebridge::Controller* controller;
@property (nonatomic, strong) NSTextField* status;
@property (nonatomic, strong) NSButton* showButton;
@property (nonatomic, strong) NSTimer* timer;
@end

static NSString* toNS(const std::string& s)
{
    return [[NSString alloc] initWithBytes:s.data() length:s.size() encoding:NSUTF8StringEncoding] ?: @"";
}

@implementation ScoreBridgePanel_v1

- (instancetype)initWithFrame:(NSRect)frame controller:(scorebridge::Controller*)controller
{
    self = [super initWithFrame:frame];
    if (!self) {
        return nil;
    }
    _controller = controller;

    NSTextField* title = [NSTextField labelWithString:@"ScoreBridge: la partitura si modifica in MuseScore"];
    title.font = [NSFont boldSystemFontOfSize:13];
    title.frame = NSMakeRect(16, frame.size.height - 34, frame.size.width - 32, 20);
    title.autoresizingMask = NSViewWidthSizable | NSViewMinYMargin;
    [self addSubview:title];

    _status = [NSTextField wrappingLabelWithString:@""];
    _status.frame = NSMakeRect(16, 52, frame.size.width - 32, frame.size.height - 92);
    _status.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    [self addSubview:_status];

    _showButton = [self button:@"Mostra MuseScore" action:@selector(show:) x:16];
    [self button:@"MuseScore…" action:@selector(chooseMuseScore:) x:176];
    [self button:@"Suoni…" action:@selector(chooseSound:) x:300];

    _timer = [NSTimer scheduledTimerWithTimeInterval:0.25 target:self selector:@selector(tick:) userInfo:nil repeats:YES];
    [self tick:nil];
    return self;
}

- (NSButton*)button:(NSString*)title action:(SEL)action x:(CGFloat)x
{
    NSButton* b = [NSButton buttonWithTitle:title target:self action:action];
    [b sizeToFit];
    NSRect r = b.frame;
    r.origin = NSMakePoint(x, 14);
    r.size.width = MAX(r.size.width, 110);
    b.frame = r;
    b.autoresizingMask = NSViewMaxYMargin;
    [self addSubview:b];
    return b;
}

- (BOOL)isFlipped
{
    return NO;
}

- (void)stop
{
    [_timer invalidate];
    _timer = nil;
}

- (void)tick:(id)sender
{
    std::string text;
    if (scorebridge::Bridge* b = _controller->bridge()) {
        text = b->statusText();
        const auto st = b->state();
        _showButton.enabled = st != scorebridge::Bridge::State::Starting;
        _showButton.title = st == scorebridge::Bridge::State::Connected ? @"Mostra MuseScore" : @"Apri MuseScore";
    } else {
        text = "Il plugin non è collegato al suo motore audio (host non supportato)";
    }
    if (scorebridge::Shared* s = _controller->shared()) {
        const std::string sound = s->soundStatus();
        if (!sound.empty()) {
            text += "\nSuoni: " + sound;
        }
    }
    _status.stringValue = toNS(text);
}

- (void)show:(id)sender
{
    if (scorebridge::Bridge* b = _controller->bridge()) {
        b->open(0);
    }
}

- (void)chooseMuseScore:(id)sender
{
    NSOpenPanel* p = [NSOpenPanel openPanel];
    p.title = @"Scegli MuseScore (la versione Drive)";
    p.allowedFileTypes = @[ @"app" ];
    p.directoryURL = [NSURL fileURLWithPath:@"/Applications"];
    if ([p runModal] != NSModalResponseOK || !p.URL) {
        return;
    }
    std::string exe = p.URL.path.UTF8String;
    exe += "/Contents/MacOS/mscore";
    scorebridge::setChosenMuseScore(exe);
    if (scorebridge::Bridge* b = _controller->bridge()) {
        b->restart();
    }
}

- (void)chooseSound:(id)sender
{
    const auto ms = scorebridge::findMuseScore();
    NSOpenPanel* p = [NSOpenPanel openPanel];
    p.title = @"Scegli i suoni (SoundFont)";
    p.allowedFileTypes = @[ @"sf2", @"sf3" ];
    if (!ms.soundFontDirs.empty()) {
        p.directoryURL = [NSURL fileURLWithPath:toNS(ms.soundFontDirs.front())];
    }
    if ([p runModal] != NSModalResponseOK || !p.URL || !_controller->shared()) {
        return;
    }
    const std::string sf = p.URL.path.UTF8String;
    // MuseScore's own MS Basic is the default: choosing it again goes back to the default
    _controller->shared()->setSoundFont(sf == ms.soundFont ? std::string() : sf);
}

@end

namespace scorebridge {
namespace {
class MacView : public CPluginView
{
public:
    explicit MacView(Controller* controller)
        : CPluginView(nullptr), m_controller(controller)
    {
        ViewRect r(0, 0, 560, 150);
        setRect(r);
        m_controller->addRef();
    }

    ~MacView() override { m_controller->release(); }

    tresult PLUGIN_API isPlatformTypeSupported(FIDString type) override
    {
        return std::strcmp(type, kPlatformTypeNSView) == 0 ? kResultTrue : kResultFalse;
    }

    tresult PLUGIN_API attached(void* parent, FIDString type) override
    {
        if (isPlatformTypeSupported(type) != kResultTrue) {
            return kResultFalse;
        }
        NSView* p = (__bridge NSView*)parent;
        m_panel = [[ScoreBridgePanel_v1 alloc] initWithFrame:NSMakeRect(0, 0, rect.getWidth(), rect.getHeight())
                                                  controller:m_controller];
        [p addSubview:m_panel];
        CPluginView::attached(parent, type);
        if (Bridge* b = m_controller->bridge()) {
            b->open(0);
        }
        return kResultOk;
    }

    tresult PLUGIN_API removed() override
    {
        if (Bridge* b = m_controller->bridge()) {
            b->hide();
        }
        [m_panel stop];
        [m_panel removeFromSuperview];
        m_panel = nil;
        return CPluginView::removed();
    }

    tresult PLUGIN_API onSize(ViewRect* r) override
    {
        CPluginView::onSize(r);
        if (m_panel && r) {
            m_panel.frame = NSMakeRect(0, 0, r->getWidth(), r->getHeight());
        }
        return kResultTrue;
    }

    tresult PLUGIN_API canResize() override { return kResultTrue; }

    tresult PLUGIN_API checkSizeConstraint(ViewRect* r) override
    {
        if (r) {
            r->right = std::max(r->right, r->left + 460);
            r->bottom = std::max(r->bottom, r->top + 130);
        }
        return kResultTrue;
    }

private:
    Controller* m_controller;
    ScoreBridgePanel_v1* m_panel = nil;
};
}

IPlugView* createEditorView(Controller* controller)
{
    return new MacView(controller);
}
}
