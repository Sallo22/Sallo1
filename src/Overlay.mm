#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include "Game.hpp"
#include <memory>

extern "C" void AeroStop(void);

static NSString *AeroText(const std::string& value) {
    return [[NSString alloc] initWithBytes:value.data() length:value.size() encoding:NSUTF8StringEncoding] ?: @"Ошибка UTF-8";
}
static UIWindow *AeroWindow() {
    UIApplication *app=UIApplication.sharedApplication;
    if (app.applicationState!=UIApplicationStateActive) return nil;
    for (UIScene *scene in app.connectedScenes) {
        if (![scene isKindOfClass:UIWindowScene.class]||scene.activationState!=UISceneActivationStateForegroundActive) continue;
        for (UIWindow *window in ((UIWindowScene*)scene).windows)
            if (window.isKeyWindow&&window.windowLevel==UIWindowLevelNormal&&!window.hidden) return window;
    }
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    for (UIWindow *window in app.windows)
        if (window.isKeyWindow&&window.windowLevel==UIWindowLevelNormal&&!window.hidden) return window;
#pragma clang diagnostic pop
    return nil;
}
static UIView *AeroSurface(UIWindow *window) {
    return window.rootViewController.view ?: window;
}

// The module never changes process privileges or code-signing policy.
static int AeroCheckTarget(NSString **message,void **handle) {
    NSBundle *bundle=NSBundle.mainBundle;
    NSDictionary *info=bundle.infoDictionary;
    NSString *reference=[NSString stringWithUTF8String:aero::target::bundle_id];
    const bool identifierMatches=[bundle.bundleIdentifier isEqualToString:reference]||
        [info[@"AeroReferenceBundleIdentifier"] isEqualToString:reference];
    if (!identifierMatches||
        ![info[@"CFBundleShortVersionString"] isEqualToString:[NSString stringWithUTF8String:aero::target::version]]||
        ![info[@"CFBundleVersion"] isEqualToString:[NSString stringWithUTF8String:aero::target::build]]) {
        *message=[NSString stringWithFormat:@"Нужна Standoff 2 %s (%s). Установлена %@ (%@).",
                  aero::target::version,aero::target::build,info[@"CFBundleShortVersionString"],info[@"CFBundleVersion"]];
        return -1;
    }
    for (uint32_t i=0;i<_dyld_image_count();++i) {
        const char *path=_dyld_get_image_name(i);
        if (!path||!strstr(path,"/UnityFramework.framework/UnityFramework")) continue;
        const auto *header=reinterpret_cast<const mach_header_64*>(_dyld_get_image_header(i));
        if (!header||header->magic!=MH_MAGIC_64||header->cputype!=CPU_TYPE_ARM64) {
            *message=@"Неподдерживаемая архитектура UnityFramework";return -1;
        }
        const auto *cursor=reinterpret_cast<const unsigned char*>(header)+sizeof(*header);
        const auto *end=cursor+header->sizeofcmds;
        bool matched=false;
        for (uint32_t j=0;j<header->ncmds&&cursor+sizeof(load_command)<=end;++j) {
            const auto *command=reinterpret_cast<const load_command*>(cursor);
            if (command->cmdsize<sizeof(load_command)||cursor+command->cmdsize>end) break;
            if (command->cmd==LC_UUID&&command->cmdsize>=sizeof(uuid_command)) {
                const auto *uuid=reinterpret_cast<const uuid_command*>(cursor);
                matched=!memcmp(uuid->uuid,aero::target::uuidBytes,16);
            }
            cursor+=command->cmdsize;
        }
        if (!matched) { *message=@"UUID UnityFramework не совпадает с проверенной сборкой";return -1; }
        if (!*handle) *handle=dlopen(path,RTLD_NOW|RTLD_NOLOAD);
        if (!*handle) { *message=@"Ожидание загрузки UnityFramework";return 0; }
        return 1;
    }
    *message=@"Ожидание UnityFramework";return 0;
}

@interface AeroOverlay : UIView {
    aero::Game _game;
    aero::Options _options;
    aero::Frame _frame;
    void *_unityHandle;
    bool _held,_hardBlocked;
    double _lastInitialize,_lastStatus;
    NSUInteger _attempts;
    CGPoint _dragOrigin;
}
@property(nonatomic,strong) UIButton *toggleButton;
@property(nonatomic,strong) UIButton *aimButton;
@property(nonatomic,strong) UIView *panel;
@property(nonatomic,strong) UIScrollView *scroll;
@property(nonatomic,strong) UILabel *status;
@property(nonatomic,strong) UILabel *coneLabel;
@property(nonatomic,strong) UILabel *speedLabel;
@property(nonatomic,strong) UILabel *distanceLabel;
@property(nonatomic,strong) NSMutableArray<UIControl*> *settings;
@property(nonatomic,strong) CADisplayLink *displayLink;
- (void)shutdown;
@end

@implementation AeroOverlay
- (instancetype)initWithFrame:(CGRect)frame {
    if (!(self=[super initWithFrame:frame])) return nil;
    self.backgroundColor=UIColor.clearColor;
    self.opaque=NO;self.multipleTouchEnabled=YES;
    self.autoresizingMask=UIViewAutoresizingFlexibleWidth|UIViewAutoresizingFlexibleHeight;
    self.settings=[NSMutableArray array];
    NSUserDefaults *defaults=NSUserDefaults.standardUserDefaults;
    NSArray<NSString*> *keys=@[@"esp",@"names",@"health",@"skeleton",@"lines",@"allies",@"aim",@"sky",@"lights"];
    bool *values[]={&_options.esp,&_options.names,&_options.health,&_options.skeleton,&_options.lines,&_options.allies,&_options.aim,&_options.sky,&_options.lights};
    for (NSUInteger i=0;i<keys.count;++i) {
        NSString *key=[@"aero.so2." stringByAppendingString:keys[i]];
        if ([defaults objectForKey:key]) *values[i]=[defaults boolForKey:key];
    }
    auto readFloat=[&](NSString *key,float fallback,float minimum,float maximum) {
        id value=[defaults objectForKey:[@"aero.so2." stringByAppendingString:key]];
        const float candidate=value ? [value floatValue] : fallback;
        return std::isfinite(candidate) ? std::clamp(candidate,minimum,maximum) : fallback;
    };
    _options.coneDegrees=readFloat(@"cone",12,1,45);
    _options.speedDegrees=readFloat(@"speed",180,20,720);
    _options.maxDistance=readFloat(@"distance",250,10,500);
    _options.theme=std::clamp((int)[defaults integerForKey:@"aero.so2.theme"],0,2);
    self.toggleButton=[self button:@"AERO" action:@selector(toggleMenu)];
    self.toggleButton.backgroundColor=[UIColor colorWithRed:0.1 green:0.3 blue:0.7 alpha:0.9];
    self.toggleButton.layer.cornerRadius=22;
    self.toggleButton.frame=CGRectMake(32,64,58,44);
    [self.toggleButton addGestureRecognizer:[[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(dragButton:)]];
    [self addSubview:self.toggleButton];
    self.aimButton=[self button:@"AIM" action:nullptr];
    self.aimButton.backgroundColor=[UIColor colorWithRed:0.65 green:0.15 blue:0.1 alpha:0.75];
    self.aimButton.layer.cornerRadius=28;
    [self.aimButton addTarget:self action:@selector(aimDown) forControlEvents:UIControlEventTouchDown];
    [self.aimButton addTarget:self action:@selector(aimUp) forControlEvents:UIControlEventTouchUpInside|UIControlEventTouchUpOutside|UIControlEventTouchCancel|UIControlEventTouchDragExit];
    [self addSubview:self.aimButton];
    self.panel=[[UIView alloc] init];self.panel.backgroundColor=[UIColor colorWithWhite:0.06 alpha:0.95];
    self.panel.layer.cornerRadius=14;self.panel.clipsToBounds=YES;self.panel.hidden=YES;
    [self addSubview:self.panel];
    self.scroll=[[UIScrollView alloc] init];[self.panel addSubview:self.scroll];
    UILabel *title=[self label:[NSString stringWithFormat:@"AERO · Standoff 2 %s",aero::target::version] size:16];
    title.frame=CGRectMake(16,12,244,24);[self.scroll addSubview:title];
    UIButton *close=[self button:@"×" action:@selector(toggleMenu)];close.frame=CGRectMake(270,10,26,26);[self.scroll addSubview:close];
    self.status=[self label:@"Ожидание игры" size:11];self.status.numberOfLines=3;
    self.status.frame=CGRectMake(16,38,270,50);[self.scroll addSubview:self.status];
    NSArray<NSString*> *labels=@[@"ESP / рамки",@"Имена",@"Здоровье",@"Скелет",@"Линии",@"Показывать союзников",@"Aimbot · удерживать AIM",@"Небо · цветной фон",@"Цвет источников света"];
    CGFloat y=94;
    for (NSUInteger i=0;i<labels.count;++i,y+=42) {
        UILabel *label=[self label:labels[i] size:13];label.frame=CGRectMake(16,y,215,32);[self.scroll addSubview:label];
        UISwitch *control=[[UISwitch alloc] init];control.tag=(NSInteger)i;control.on=*values[i];
        control.frame=CGRectMake(238,y,51,31);[control addTarget:self action:@selector(changeSwitch:) forControlEvents:UIControlEventValueChanged];
        [self.scroll addSubview:control];[self.settings addObject:control];
    }
    self.coneLabel=[self label:@"" size:12];[self addSliderAt:y label:self.coneLabel tag:10 value:_options.coneDegrees min:1 max:45];y+=65;
    self.speedLabel=[self label:@"" size:12];[self addSliderAt:y label:self.speedLabel tag:11 value:_options.speedDegrees min:20 max:720];y+=65;
    self.distanceLabel=[self label:@"" size:12];[self addSliderAt:y label:self.distanceLabel tag:12 value:_options.maxDistance min:10 max:500];y+=65;
    NSArray<NSString*> *themes=@[@"Лёд",@"Фиолет",@"Закат"];
    for (NSUInteger i=0;i<themes.count;++i) {
        UIButton *button=[self button:themes[i] action:@selector(changeTheme:)];button.tag=20+(NSInteger)i;
        button.frame=CGRectMake(16+i*94,y,88,34);button.layer.cornerRadius=8;
        button.layer.borderColor=UIColor.cyanColor.CGColor;
        [self.scroll addSubview:button];[self.settings addObject:button];
    }
    y+=48;
    UILabel *hint=[self label:@"Наведение действует только при удержании AIM.\nДистанция указана в единицах игрового мира." size:11];
    hint.numberOfLines=2;hint.frame=CGRectMake(16,y,270,38);[self.scroll addSubview:hint];y+=46;
    NSArray<NSString*> *actions=@[@"Повторить подключение",@"Копировать диагностику",@"Остановить модуль"];
    SEL selectors[]={@selector(retry),@selector(copyDiagnostic),@selector(stopModule)};
    for (NSUInteger i=0;i<actions.count;++i,y+=42) {
        UIButton *button=[self button:actions[i] action:selectors[i]];button.frame=CGRectMake(16,y,270,34);
        button.backgroundColor=[UIColor colorWithWhite:0.2 alpha:1];button.layer.cornerRadius=8;[self.scroll addSubview:button];
    }
    self.scroll.contentSize=CGSizeMake(306,y+16);
    [self updateLabels];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(suspend) name:UIApplicationWillResignActiveNotification object:nil];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(resume) name:UIApplicationDidBecomeActiveNotification object:nil];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(stopModule) name:UIApplicationWillTerminateNotification object:nil];
    self.displayLink=[CADisplayLink displayLinkWithTarget:self selector:@selector(tick:)];
    self.displayLink.preferredFrameRateRange=CAFrameRateRangeMake(30,60,60);
    [self.displayLink addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    return self;
}
- (UILabel*)label:(NSString*)text size:(CGFloat)size {
    UILabel *label=[[UILabel alloc] init];label.text=text;label.textColor=UIColor.whiteColor;
    label.font=[UIFont systemFontOfSize:size];return label;
}
- (UIButton*)button:(NSString*)title action:(SEL)action {
    UIButton *button=[UIButton buttonWithType:UIButtonTypeSystem];[button setTitle:title forState:UIControlStateNormal];
    [button setTitleColor:UIColor.whiteColor forState:UIControlStateNormal];button.titleLabel.font=[UIFont boldSystemFontOfSize:13];
    if (action) [button addTarget:self action:action forControlEvents:UIControlEventTouchUpInside];return button;
}
- (void)addSliderAt:(CGFloat)y label:(UILabel*)label tag:(NSInteger)tag value:(float)value min:(float)minimum max:(float)maximum {
    label.frame=CGRectMake(16,y,270,22);[self.scroll addSubview:label];
    UISlider *slider=[[UISlider alloc] initWithFrame:CGRectMake(16,y+24,270,30)];
    slider.tag=tag;slider.minimumValue=minimum;slider.maximumValue=maximum;slider.value=value;
    [slider addTarget:self action:@selector(changeSlider:) forControlEvents:UIControlEventValueChanged];
    [self.scroll addSubview:slider];[self.settings addObject:slider];
}
- (void)updateLabels {
    self.coneLabel.text=[NSString stringWithFormat:@"Угол от прицела: %.0f°",_options.coneDegrees];
    self.speedLabel.text=[NSString stringWithFormat:@"Скорость наведения: %.0f°/с",_options.speedDegrees];
    self.distanceLabel.text=[NSString stringWithFormat:@"Максимальная дистанция: %.0f",_options.maxDistance];
    for (int i=0;i<3;++i) {
        UIView *button=[self.scroll viewWithTag:20+i];button.layer.borderWidth=_options.theme==i ? 2 : 0;
        button.backgroundColor=[UIColor colorWithWhite:_options.theme==i ? 0.3 : 0.17 alpha:1];
    }
}
- (void)changeTheme:(UIButton*)sender {
    _options.theme=std::clamp((int)sender.tag-20,0,2);
    [NSUserDefaults.standardUserDefaults setInteger:_options.theme forKey:@"aero.so2.theme"];
    [self updateLabels];
}
- (void)changeSwitch:(UISwitch*)sender {
    bool *values[]={&_options.esp,&_options.names,&_options.health,&_options.skeleton,&_options.lines,&_options.allies,&_options.aim,&_options.sky,&_options.lights};
    if (sender.tag<0||sender.tag>=9) return;
    *values[sender.tag]=sender.on;
    NSArray *keys=@[@"esp",@"names",@"health",@"skeleton",@"lines",@"allies",@"aim",@"sky",@"lights"];
    [NSUserDefaults.standardUserDefaults setBool:sender.on forKey:[@"aero.so2." stringByAppendingString:keys[sender.tag]]];
    _held=false;
}
- (void)changeSlider:(UISlider*)sender {
    NSString *key=nil;
    if (sender.tag==10) { _options.coneDegrees=sender.value;key=@"cone"; }
    if (sender.tag==11) { _options.speedDegrees=sender.value;key=@"speed"; }
    if (sender.tag==12) { _options.maxDistance=sender.value;key=@"distance"; }
    if (key) [NSUserDefaults.standardUserDefaults setFloat:sender.value forKey:[@"aero.so2." stringByAppendingString:key]];
    [self updateLabels];
}
- (void)toggleMenu { self.panel.hidden=!self.panel.hidden;_held=false; }
- (void)aimDown { if (_game.ready()&&_options.aim&&!_frame.aimBlocked&&!_hardBlocked) _held=true; }
- (void)aimUp { _held=false; }
- (void)dragButton:(UIPanGestureRecognizer*)gesture {
    if (gesture.state==UIGestureRecognizerStateBegan) _dragOrigin=self.toggleButton.center;
    CGPoint translation=[gesture translationInView:self];
    self.toggleButton.center=CGPointMake(_dragOrigin.x+translation.x,_dragOrigin.y+translation.y);
    [self setNeedsLayout];
}
- (void)layoutSubviews {
    [super layoutSubviews];
    UIEdgeInsets safe=self.safeAreaInsets;
    CGFloat width=CGRectGetWidth(self.bounds),height=CGRectGetHeight(self.bounds);
    CGPoint center=self.toggleButton.center;
    center.x=std::clamp(center.x,safe.left+30,std::max(safe.left+30,width-safe.right-30));
    center.y=std::clamp(center.y,safe.top+24,std::max(safe.top+24,height-safe.bottom-24));
    self.toggleButton.center=center;
    const CGFloat panelHeight=std::max((CGFloat)80,std::min((CGFloat)600,height-safe.top-safe.bottom-16));
    const CGFloat panelWidth=std::max((CGFloat)80,std::min((CGFloat)306,width-safe.left-safe.right-16));
    self.panel.frame=CGRectMake(safe.left+8,safe.top+8,panelWidth,panelHeight);
    self.scroll.frame=self.panel.bounds;
    self.aimButton.frame=CGRectMake(std::max(safe.left+8,width-safe.right-88),std::max(safe.top+8,height-safe.bottom-160),64,64);
}
- (UIView*)hitTest:(CGPoint)point withEvent:(UIEvent*)event {
    if (self.hidden||self.alpha<0.01) return nil;
    if (!self.panel.hidden&&CGRectContainsPoint(self.panel.frame,point))
        return [self.panel hitTest:[self convertPoint:point toView:self.panel] withEvent:event];
    for (UIView *view in @[self.toggleButton,self.aimButton])
        if (!view.hidden&&view.userInteractionEnabled&&CGRectContainsPoint(view.frame,point))
            return [view hitTest:[self convertPoint:point toView:view] withEvent:event];
    return nil;
}
- (void)tick:(CADisplayLink*)link {
    @autoreleasepool {
        if (UIApplication.sharedApplication.applicationState!=UIApplicationStateActive) return;
        UIWindow *window=AeroWindow();
        UIView *surface=window ? AeroSurface(window) : nil;
        if (surface&&self.superview!=surface) { [self removeFromSuperview];self.frame=surface.bounds;[surface addSubview:self]; }
        if (!window||!self.superview) { _held=false;_frame.players.clear();return; }
        if (!_game.ready()&&!_hardBlocked&&_attempts<60&&link.timestamp-_lastInitialize>=1) {
            _lastInitialize=link.timestamp;++_attempts;
            NSString *message=nil;const int checked=AeroCheckTarget(&message,&_unityHandle);
            if (checked<0) { _hardBlocked=true;self.status.text=message; }
            else if (!checked) self.status.text=message;
            else if (!_game.initialize(_unityHandle)) self.status.text=AeroText(_game.diagnostic());
        }
        const bool available=_game.ready()&&!_hardBlocked;
        for (UIControl *control in self.settings) control.enabled=available;
        self.aimButton.hidden=!_options.aim||!available;
        self.aimButton.enabled=available&&!_frame.aimBlocked&&self.panel.hidden;
        if (!self.aimButton.enabled) _held=false;
        if (available) {
            _frame=_game.tick(link.timestamp,CGRectGetWidth(self.bounds),CGRectGetHeight(self.bounds),_options,_held);
            if (link.timestamp-_lastStatus>=0.4) { self.status.text=AeroText(_frame.status);_lastStatus=link.timestamp; }
        }
        [self setNeedsDisplay];
    }
}
- (void)drawRect:(CGRect)rect {
    (void)rect;
    CGContextRef context=UIGraphicsGetCurrentContext();
    if (!context||!_game.ready()||_hardBlocked) return;
    const CGFloat width=CGRectGetWidth(self.bounds),height=CGRectGetHeight(self.bounds);
    if (_options.aim&&std::isfinite(_frame.circleRadius)&&_frame.circleRadius>0) {
        [[UIColor colorWithWhite:1 alpha:0.6] setStroke];CGContextSetLineWidth(context,1);
        CGFloat r=std::min((CGFloat)_frame.circleRadius,std::max(width,height)*2);
        CGContextStrokeEllipseInRect(context,CGRectMake(width/2-r,height/2-r,2*r,2*r));
    }
    if (!_options.esp) return;
    NSDictionary *attributes=@{NSFontAttributeName:[UIFont boldSystemFontOfSize:11],NSForegroundColorAttributeName:UIColor.whiteColor,
                              NSStrokeColorAttributeName:UIColor.blackColor,NSStrokeWidthAttributeName:@(-2)};
    for (const auto& player:_frame.players) {
        UIColor *color=player.selected ? UIColor.yellowColor : player.ally ? UIColor.cyanColor : UIColor.redColor;
        [color setStroke];CGContextSetLineWidth(context,1.3);
        if (player.hasBox) {
            CGRect box=CGRectMake(player.topLeft.x,player.topLeft.y,player.bottomRight.x-player.topLeft.x,player.bottomRight.y-player.topLeft.y);
            CGContextStrokeRect(context,box);
            if (_options.health&&player.maxHealth>0) {
                const CGFloat fraction=std::clamp((CGFloat)player.health/player.maxHealth,(CGFloat)0,(CGFloat)1);
                [UIColor.blackColor setFill];CGContextFillRect(context,CGRectMake(box.origin.x-7,box.origin.y-1,4,box.size.height+2));
                [UIColor.greenColor setFill];CGContextFillRect(context,CGRectMake(box.origin.x-6,CGRectGetMaxY(box)-box.size.height*fraction,2,box.size.height*fraction));
            }
        }
        if (_options.lines) {
            [color setStroke];CGContextMoveToPoint(context,width/2,height-10);
            CGContextAddLineToPoint(context,player.head.x,player.head.y);CGContextStrokePath(context);
        }
        if (_options.skeleton) for (const auto& edge:aero::target::edges) {
            const auto a=player.bones[edge[0]],b=player.bones[edge[1]];
            if (!a||!b) continue;
            [color setStroke];CGContextMoveToPoint(context,a->x,a->y);CGContextAddLineToPoint(context,b->x,b->y);CGContextStrokePath(context);
        }
        NSString *name=_options.names ? AeroText(player.name) : @"";
        NSString *text=[NSString stringWithFormat:@"%@ %@%.0f",name,name.length ? @"· " : @"",player.distance];
        CGSize size=[text sizeWithAttributes:attributes];
        const CGFloat y=player.hasBox ? player.topLeft.y-16 : player.head.y-18;
        [text drawAtPoint:CGPointMake(player.head.x-size.width/2,y) withAttributes:attributes];
    }
}
- (void)suspend { _held=false;self.displayLink.paused=YES;_game.clear();_frame.players.clear();[self setNeedsDisplay]; }
- (void)resume { _held=false;self.displayLink.paused=NO; }
- (void)retry { _held=false;_game.clear();_game=aero::Game();_hardBlocked=false;_attempts=0;_lastInitialize=0;self.status.text=@"Повторная проверка сборки"; }
- (void)copyDiagnostic {
    UIPasteboard.generalPasteboard.string=[NSString stringWithFormat:@"AERO target=%s build=%s uuid=%s\n%@\n%@",
                                          aero::target::version,aero::target::build,aero::target::unity_uuid,self.status.text,AeroText(_game.diagnostic())];
}
- (void)stopModule { AeroStop(); }
- (void)shutdown {
    _held=false;[self.displayLink invalidate];self.displayLink=nil;
    [[NSNotificationCenter defaultCenter] removeObserver:self];_game.clear();_frame.players.clear();
    [self removeFromSuperview];if (_unityHandle) { dlclose(_unityHandle);_unityHandle=nullptr; }
}
@end

static AeroOverlay *AeroView;
static NSTimer *AeroBootstrap;
extern "C" __attribute__((visibility("default"))) void AeroStart(void) {
    if (!NSThread.isMainThread) { dispatch_async(dispatch_get_main_queue(),^{ AeroStart(); });return; }
    if (AeroView||AeroBootstrap) return;
    AeroBootstrap=[NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *timer) {
        UIWindow *window=AeroWindow();if (!window) return;
        UIView *surface=AeroSurface(window);
        AeroView=[[AeroOverlay alloc] initWithFrame:surface.bounds];[surface addSubview:AeroView];
        [timer invalidate];AeroBootstrap=nil;
    }];
}
extern "C" __attribute__((visibility("default"))) void AeroStop(void) {
    if (!NSThread.isMainThread) { dispatch_async(dispatch_get_main_queue(),^{ AeroStop(); });return; }
    [AeroBootstrap invalidate];AeroBootstrap=nil;[AeroView shutdown];AeroView=nil;
}
__attribute__((constructor)) static void AeroBootstrapModule() {
    dispatch_async(dispatch_get_main_queue(),^{ AeroStart(); });
}
