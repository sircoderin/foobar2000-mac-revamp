//
//  MVListenMenu.mm
//  foo_vis_milkdrop
//

#import "MVListenMenu.h"
#import "../Integration/MVConfig.h"
#import "../Integration/MVInputDevices.h"
#include "../Core/InputSourceCore.h"

@interface MVListenChoice : NSObject
@property (nonatomic, readonly) milk::InputMenuItem::Kind kind;
@property (nonatomic, readonly, copy) NSString *uid;
@property (nonatomic, readonly, copy) NSString *name;
@end

@implementation MVListenChoice
- (instancetype)initWithKind:(milk::InputMenuItem::Kind)kind uid:(NSString *)uid name:(NSString *)name {
    if ((self = [super init])) {
        _kind = kind;
        _uid = [uid copy];
        _name = [name copy];
    }
    return self;
}
@end

static NSString *str(const std::string &s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }

NSArray<NSMenuItem *> *MVListenMenuItems(BOOL includeHeading, id target, SEL action) {
    using K = milk::InputMenuItem::Kind;
    NSString *uid = MVIdleInputUID() ?: @"";
    NSString *name = MVIdleInputName() ?: @"";
    const std::vector<milk::InputDevice> devices = [MVInputDevices.shared devices];
    const milk::MicAccess access = [MVInputDevices.shared access];
    NSMutableArray<NSMenuItem *> *out = [NSMutableArray array];
    for (const milk::InputMenuItem &it : milk::inputMenu(devices, uid.UTF8String ?: "", name.UTF8String ?: "", access)) {
        if (it.kind == K::Heading && !includeHeading) continue;
        if (it.kind == K::AccessOff) [out addObject:[NSMenuItem separatorItem]];
        NSMenuItem *mi = [[NSMenuItem alloc] initWithTitle:str(it.title) action:nil keyEquivalent:@""];
        mi.enabled = it.enabled;
        mi.state = it.checked ? NSControlStateValueOn : NSControlStateValueOff;
        mi.representedObject = [[MVListenChoice alloc] initWithKind:it.kind uid:str(it.uid) name:str(it.title)];
        if (it.enabled && it.kind != K::Heading && it.kind != K::Missing) {
            mi.target = target;
            mi.action = action;
        }
        [out addObject:mi];
    }
    return out;
}

void MVApplyListenChoice(NSMenuItem *item) {
    using K = milk::InputMenuItem::Kind;
    MVListenChoice *c = [item.representedObject isKindOfClass:[MVListenChoice class]] ? item.representedObject : nil;
    if (!c) return;
    switch (c.kind) {
        case K::Nothing:
            MVSetIdleInput(@"", @"");
            break;
        case K::Device:
            MVSetIdleInput(c.uid, c.name);
            if ([MVInputDevices.shared access] == milk::MicAccess::Unknown)
                [MVInputDevices.shared requestAccess:^(milk::MicAccess) {}];
            break;
        case K::AccessOff:
            [MVInputDevices.shared openPrivacySettings];
            break;
        default:
            break;
    }
}
