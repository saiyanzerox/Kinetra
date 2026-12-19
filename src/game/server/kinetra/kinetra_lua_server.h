//========= Kinetra Project, Copyright SaiyanZeroX. All rights reserved. ============//
//
// Purpose: Server-side LuaJIT game system, exports, and console commands.
//
//=============================================================================//

#ifndef KINETRA_LUA_SERVER_H
#define KINETRA_LUA_SERVER_H

#ifdef _WIN32
#pragma once
#endif

#include "igamesystem.h"
#include "kinetra_mod_manager.h"

//-----------------------------------------------------------------------------
// Purpose: Manages the Server realm LuaJIT state and mod lifecycle.
//-----------------------------------------------------------------------------
class CKinetraLuaServerSystem : public CAutoGameSystemPerFrame
{
public:
	CKinetraLuaServerSystem();

	virtual char const	*Name() OVERRIDE { return "CKinetraLuaServerSystem"; }
	virtual bool		Init() OVERRIDE;
	virtual void		Shutdown() OVERRIDE;
	virtual void		LevelInitPreEntity() OVERRIDE;
	virtual void		FrameUpdatePostEntityThink() OVERRIDE;

	int					ReloadMods( const char *pszReason = "manual" );
	int					GetLoadedModCount() const { return m_ModManager.GetLoadedModCount(); }
	const CKinetraModManager &GetModManager() const { return m_ModManager; }
	CKinetraModManager	&GetModManager() { return m_ModManager; }

private:
	CKinetraModManager	m_ModManager;
};

CKinetraLuaServerSystem &KinetraLuaServer();

#endif // KINETRA_LUA_SERVER_H
