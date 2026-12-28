#pragma once

#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <type_traits>

namespace ez { namespace dsp {

// One control producer and one audio consumer. Each has a private slot.
// The atomic hands off the third slot and marks whether it contains a new value.
template<class Settings>
class SnapshotExchange
{
	static_assert(std::is_trivially_copyable<Settings>::value, "Snapshots must own their data");
	static_assert(ATOMIC_INT_LOCK_FREE == 2, "Audio exchange must be lock-free");

public:
	void publish(const Settings& settings) noexcept
	{
		slots_[writer_] = settings;
		writer_ = middle_.exchange(writer_ | ready, std::memory_order_acq_rel) & ~ready;
	}

	bool take(Settings& settings) noexcept
	{
		if (!(middle_.load(std::memory_order_acquire) & ready))
			return false;
		reader_ = middle_.exchange(reader_, std::memory_order_acq_rel) & ~ready;
		settings = slots_[reader_];
		return true;
	}

private:
	static constexpr unsigned ready = 4;
	std::array<Settings, 3> slots_{};
	std::atomic<unsigned> middle_{1};
	unsigned writer_ = 0;
	unsigned reader_ = 2;
};

struct SessionSettings
{
	static constexpr std::size_t count = 16;
	static constexpr std::size_t bypassAll = 0;
	std::array<int, count> values{};
};

struct Settings
{
	static constexpr int maxBands = 31;
	struct Band
	{
		float frequency = 0;
		float gain = 0;
	};

	SessionSettings effectSettings;
	std::array<Band, maxBands> bands{};
	int bandCount = 0;
	bool eqOn = false;
	float balance = 0;
	float normalization = 0;
	float volumeLeveling = 0;
	float masterGain = 0;
	float filterQ = 1;

	bool valid() const noexcept
	{
		if (bandCount < 1 || bandCount > maxBands ||
			!validLevel(balance) || !validLevel(normalization) || !validLevel(masterGain) ||
			!std::isfinite(volumeLeveling) || volumeLeveling < 0 || volumeLeveling > 4 ||
			!std::isfinite(filterQ) || filterQ <= 0 || filterQ > 100)
			return false;

		for (int i = 0; i < bandCount; ++i)
			if (!std::isfinite(bands[i].frequency) || bands[i].frequency < 10 ||
				bands[i].frequency > 21000 || !validLevel(bands[i].gain))
				return false;
		return true;
	}

	static bool validLevel(float level) noexcept
	{
		return std::isfinite(level) && std::abs(level) <= 120;
	}
};

}}
