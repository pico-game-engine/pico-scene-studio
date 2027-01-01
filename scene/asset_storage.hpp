#pragma once
#include <cstddef>
size_t assetStorageSize(const char *path);
size_t assetStorageRead(const char *path, void *target, size_t count);
void *assetStorageOpen(const char *path);
void assetStorageClose(void *handle);
bool assetStorageSeek(void *handle, size_t offset);
size_t assetStorageReadChunk(void *handle, void *target, size_t count);
