#import "AlbumGridCallbacks.h"
#import "../UI/AlbumGridController.h"
#import <mutex>

static std::mutex g_controllersMutex;
static NSHashTable<AlbumGridController *> *g_controllers;

AlbumGridCallbackManager& AlbumGridCallbackManager::instance() {
    static AlbumGridCallbackManager manager;
    return manager;
}

void AlbumGridCallbackManager::registerController(AlbumGridController* controller) {
    std::lock_guard<std::mutex> lock(g_controllersMutex);
    if (!g_controllers) {
        g_controllers = [NSHashTable weakObjectsHashTable];
    }
    [g_controllers addObject:controller];
}

void AlbumGridCallbackManager::unregisterController(AlbumGridController* controller) {
    std::lock_guard<std::mutex> lock(g_controllersMutex);
    [g_controllers removeObject:controller];
}

void AlbumGridCallbackManager::onLibraryItemsAdded(metadb_handle_list_cref items) {
    dispatch_async(dispatch_get_main_queue(), ^{
        std::lock_guard<std::mutex> lock(g_controllersMutex);
        for (AlbumGridController *c in g_controllers) {
            [c handleLibraryItemsAdded];
        }
    });
}

void AlbumGridCallbackManager::onLibraryItemsRemoved(metadb_handle_list_cref items) {
    dispatch_async(dispatch_get_main_queue(), ^{
        std::lock_guard<std::mutex> lock(g_controllersMutex);
        for (AlbumGridController *c in g_controllers) {
            [c handleLibraryItemsRemoved];
        }
    });
}

void AlbumGridCallbackManager::onLibraryItemsModified(metadb_handle_list_cref items) {
    dispatch_async(dispatch_get_main_queue(), ^{
        std::lock_guard<std::mutex> lock(g_controllersMutex);
        for (AlbumGridController *c in g_controllers) {
            [c handleLibraryItemsModified];
        }
    });
}

void AlbumGridCallbackManager_registerController(AlbumGridController* controller) {
    AlbumGridCallbackManager::instance().registerController(controller);
}

void AlbumGridCallbackManager_unregisterController(AlbumGridController* controller) {
    AlbumGridCallbackManager::instance().unregisterController(controller);
}

class album_grid_library_callback : public library_callback {
public:
    void on_items_added(metadb_handle_list_cref items) override {
        AlbumGridCallbackManager::instance().onLibraryItemsAdded(items);
    }
    void on_items_removed(metadb_handle_list_cref items) override {
        AlbumGridCallbackManager::instance().onLibraryItemsRemoved(items);
    }
    void on_items_modified(metadb_handle_list_cref items) override {
        AlbumGridCallbackManager::instance().onLibraryItemsModified(items);
    }
};

FB2K_SERVICE_FACTORY(album_grid_library_callback);
