// The order of the time and date columns in the load and save game menus (savelistsort.h).

#include "savelistsort.h"

#include <algorithm>
#include <iostream>
#include <vector>

namespace {

using Time = std::chrono::system_clock::time_point;

int Failures = 0;

void Expect(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "failed: " << what << "\n";
		++Failures;
	}
}

Time At(int year, unsigned month, unsigned day, int hour, int minute, int second)
{
	using namespace std::chrono;
	return sys_days(std::chrono::year(year) / std::chrono::month(month) / std::chrono::day(day)) + hours(hour) + minutes(minute) + seconds(second);
}

std::vector<Time> Sorted(std::vector<Time> times, bool ascending)
{
	std::sort(times.begin(), times.end(), [ascending](Time a, Time b) {
		const int order = Compare_Save_Times(a, b);
		return (ascending ? order : -order) < 0;
	});
	return times;
}

} // namespace

int main()
{
	const Time december = At(2026, 12, 30, 23, 59, 59);
	const Time january = At(2027, 1, 2, 0, 0, 1);
	Expect(Compare_Save_Times(december, january) < 0, "30.12.2026 is older than 02.01.2027");
	Expect(Compare_Save_Times(january, december) > 0, "02.01.2027 is newer than 30.12.2026");
	Expect(Compare_Save_Times(january, january) == 0, "same time");

	// Oldest first: month and year boundaries, and three saves of one day.
	const std::vector<Time> oldest_first = {
		At(2025, 12, 31, 12, 0, 0),
		At(2026, 11, 30, 23, 0, 0),
		At(2026, 12, 1, 1, 0, 0),
		At(2026, 12, 30, 9, 5, 0),
		At(2026, 12, 30, 9, 5, 1),
		At(2026, 12, 30, 10, 0, 0),
		At(2027, 1, 2, 0, 0, 1),
	};
	const std::vector<Time> newest_first(oldest_first.rbegin(), oldest_first.rend());
	const std::vector<Time> mixed = { oldest_first[4], oldest_first[6], oldest_first[0], oldest_first[5], oldest_first[2], oldest_first[3], oldest_first[1] };
	Expect(Sorted(mixed, true) == oldest_first, "ascending list");
	Expect(Sorted(mixed, false) == newest_first, "descending list");
	return Failures == 0 ? 0 : 1;
}
