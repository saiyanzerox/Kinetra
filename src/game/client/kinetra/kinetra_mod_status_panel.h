//========= Kinetra Project, Copyright SaiyanZeroX. All rights reserved. ============//
//
// Purpose: Minimal fallback status indicator showing loaded Kinetra mod count.
//
//=============================================================================//

#ifndef KINETRA_MOD_STATUS_PANEL_H
#define KINETRA_MOD_STATUS_PANEL_H

#ifdef _WIN32
#pragma once
#endif

#include <vgui/VGUI.h>

abstract_class IKinetraModStatusPanel
{
public:
	virtual void		Create( vgui::VPANEL parent ) = 0;
	virtual void		Destroy( void ) = 0;
};

extern IKinetraModStatusPanel *kinetramodstatus;

#endif // KINETRA_MOD_STATUS_PANEL_H
