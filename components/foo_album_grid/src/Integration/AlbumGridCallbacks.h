#pragma once

#import <Cocoa/Cocoa.h>
#include "../fb2k_sdk.h"

@class AlbumGridController;

class AlbumGridCallbackManager {
public:
    static AlbumGridCallbackManager& instance();

    void registerController(AlbumGridController* controller);
    void unregisterController(AlbumGridController* controller);

    void onLibraryItemsAdded(metadb_handle_list_cref items);
    void onLibraryItemsRemoved(metadb_handle_list_cref items);
    void onLibraryItemsModified(metadb_handle_list_cref items);

private:
    AlbumGridCallbackManager() = default;
};

void AlbumGridCallbackManager_registerController(AlbumGridController* controller);
void AlbumGridCallbackManager_unregisterController(AlbumGridController* controller);
