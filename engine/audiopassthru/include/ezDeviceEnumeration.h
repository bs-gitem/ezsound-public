#pragma once

#include "ezEndpointPolicy.h"
#include <stddef.h>

namespace ez { namespace enumeration {

template<class T, size_t Capacity>
bool fitsDeviceTable(unsigned count, const T (&)[Capacity])
{
	return count <= Capacity;
}

template<size_t Capacity>
bool copyString(wchar_t (&destination)[Capacity], const wchar_t* source)
{
	destination[0] = L'\0';
	if (source == nullptr)
		return false;
	size_t length = 0;
	while (length < Capacity && source[length] != L'\0')
		++length;
	if (length == 0 || length == Capacity)
		return false;
	wmemcpy(destination, source, length + 1);
	return true;
}

}}
