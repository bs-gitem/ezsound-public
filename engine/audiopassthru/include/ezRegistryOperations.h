#pragma once

#include <windows.h>
#include "ezRegistryNamespace.h"

namespace ez { namespace registry {

inline bool missing(LSTATUS status)
{
	return status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
}

template<class Action>
LSTATUS mutate(int keyClass, const wchar_t* path, Action action)
{
	const auto target = mutationPath(keyClass, path);
	return target.empty() ? ERROR_ACCESS_DENIED : action(target.c_str());
}

template<class Action>
LSTATUS removeTree(int keyClass, const wchar_t* path, Action erase)
{
	const auto status = mutate(keyClass, path, erase);
	return missing(status) ? ERROR_SUCCESS : status;
}

template<class Key, class Use, class Close>
LSTATUS useKey(Key key, Use use, Close close)
{
	const auto result = use(key);
	const auto closed = close(key);
	return result != ERROR_SUCCESS ? result : closed;
}

template<class Key, class Open, class Use, class Close>
LSTATUS withKey(Open open, Use use, Close close)
{
	Key key{};
	const auto result = open(&key);
	return result == ERROR_SUCCESS ? useKey(key, use, close) : result;
}

}}
