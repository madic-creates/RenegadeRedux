#pragma once

// Where GenericDataSafeClass::Say_Security_Fault sends its "tampering detected" text. The data safe also checks itself
// while the game shuts down (LookupTableMgrClass::Shutdown deletes the definitions and their safe values), after the
// network is gone; then there is nobody to tell, and cNetwork::Get_My_Id would read a null client connection.
enum class DataSafeFaultReport
{
	None,		// no connection: say nothing
	Host,		// public text from the host (also client-server, as in single player)
	Client,		// public text from this client's id
};

inline DataSafeFaultReport Select_Data_Safe_Fault_Report(bool i_am_server, bool i_am_client)
{
	if (i_am_server) {
		return DataSafeFaultReport::Host;
	}
	if (i_am_client) {
		return DataSafeFaultReport::Client;
	}
	return DataSafeFaultReport::None;
}
