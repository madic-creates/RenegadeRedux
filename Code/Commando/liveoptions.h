#pragma once

// Live graphics options (docs/specs/live-graphics-options.md): option changes are queued (Request_Apply) and applied
// between frames by the main loop (Apply_Pending, next to the pending resolution change), with a one-frame wait text.

#include "rhi/rhi.h"

namespace LiveOptions
{
	// Apply the renderer options at the start of the next main loop pass.
	void	Request_Apply (void);
	// Called by the main loop: when requested and something needs re-creating, show the wait text for one frame,
	// let the device rebuild (DX8Wrapper::Apply_Options), then invalidate the textures if the rebuild asks for it.
	void	Apply_Pending (void);
	const RhiApplyResult &	Last_Result (void);
	// True once after an apply that switched a feature off or let the upscaler fall back (Apply_Failure_Shown):
	// the options notes then show the message naming them (Last_Result).
	bool	Take_Failure (void);

	// Set one option as the options screen does: its INI value (cUserOptions) and the renderer value (Rhi_Set_*).
	// ini_key is compared case-insensitively ("Hdr" finds HDR). False for an unknown key.
	bool	Set_Option (const char *ini_key, int value);
	// The INI value (cUserOptions) of an option Set_Option knows; false for an unknown key.
	bool	Get_Option (const char *ini_key, int &value);
	// "Key=value[,Key=value...]": Set_Option for each; returns how many were set. Unknown keys are reported on stderr.
	int	Set_Options_From_Text (const char *text);
}
