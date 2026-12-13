//
//  MVTrackAnalyzer.h
//  foo_vis_milkdrop
//
//  Decodes one track in the background (serial utility-QoS queue) and runs
//  vj::analyzeTrack on it. Holds no cache: the caller owns vj::MapCache.
//
//  Main-thread API. One job at a time: a new request aborts the running one.
//  The completion runs on the main thread, only for the latest request that
//  was neither cancelled nor superseded; a cancelled or superseded job never
//  fires its completion (not even with null). Nothing fires after -shutdown
//  or once g_mvShutDown is set. The map is null when decoding or analysis
//  failed (open error, sample rate change mid-stream, no audio).
//

#pragma once

#import <Foundation/Foundation.h>
#include "../Core/TrackAnalysisCore.h"
#include <cstdint>
#include <memory>

NS_ASSUME_NONNULL_BEGIN

typedef void (^MVTrackAnalysisCompletion)(NSString *key, std::shared_ptr<const vj::TrackMap> map);

@interface MVTrackAnalyzer : NSObject

+ (instancetype)shared;

// `path` is the foobar2000 location path (metadb_handle::get_path), UTF-8.
- (void)analyzePath:(NSString *)path
            subsong:(uint32_t)subsong
                key:(NSString *)key
         completion:(MVTrackAnalysisCompletion)completion;

// Aborts the running job; its completion never fires.
- (void)cancel;

// Idempotent, safe when no job ever ran. Cancels the running job; later
// requests are ignored. Called at quit by MVVisualizerShutdownAll.
- (void)shutdown;

@end

NS_ASSUME_NONNULL_END
