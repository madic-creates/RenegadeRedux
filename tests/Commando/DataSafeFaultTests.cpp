// Where the DataSafe tamper message goes (datasafefault.h): never to a network that is not there.

#include "datasafefault.h"

#include <iostream>

namespace {

int Failures = 0;

void Expect(bool server, bool client, DataSafeFaultReport expected)
{
	DataSafeFaultReport got = Select_Data_Safe_Fault_Report(server, client);
	if (got != expected) {
		std::cerr << "server=" << server << " client=" << client << ": got " << int(got) << ", expected "
			<< int(expected) << "\n";
		++Failures;
	}
}

} // namespace

int main()
{
	// Host (also a client-server, as in single player): public text from the host.
	Expect(true, false, DataSafeFaultReport::Host);
	Expect(true, true, DataSafeFaultReport::Host);
	// Pure client: text from this client's id.
	Expect(false, true, DataSafeFaultReport::Client);
	// No connection (game shutdown after the network is gone): nothing to send, and no Get_My_Id on a null connection.
	Expect(false, false, DataSafeFaultReport::None);
	return Failures == 0 ? 0 : 1;
}
