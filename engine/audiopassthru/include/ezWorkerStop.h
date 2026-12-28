#pragma once

namespace ez { namespace worker {

enum class WaitResult { finished, pending, failed };

template<class Wait, class Close>
WaitResult stop(Wait wait, Close close)
{
	const auto result = wait();
	if (result == WaitResult::finished)
		close();
	return result;
}

}}
