#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace ez { namespace state {

template<std::size_t Capacity>
struct PlaybackSnapshot
{
	wchar_t endpoint[Capacity]{};
	float volume = 0.0f;
	int muted = 0;

	bool valid() const
	{
		return endpoint[0] != L'\0' && std::find(endpoint, endpoint + Capacity, L'\0') != endpoint + Capacity &&
			std::isfinite(volume) && volume >= 0.0f && volume <= 1.0f && (muted == 0 || muted == 1);
	}
};

template<class Restore, class Clear>
auto restorePending(Restore restore, Clear clear) -> decltype(restore())
{
	const auto result = restore();
	return result < 0 ? result : clear();
}

template<class Restore>
class Rollback
{
public:
	explicit Rollback(Restore restore) : restore_(restore) {}
	Rollback(const Rollback&) = delete;
	Rollback& operator=(const Rollback&) = delete;
	~Rollback() { if (!keep_) restore_(); }
	void keep() { keep_ = true; }

private:
	Restore restore_;
	bool keep_ = false;
};

}}
