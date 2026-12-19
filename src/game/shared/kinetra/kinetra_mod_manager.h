//========= Kinetra Project, Copyright SaiyanZeroX. All rights reserved. ============//
//
// Purpose: Runtime mods/ directory management, discovery, and hot-reload.
//
//=============================================================================//

#ifndef KINETRA_MOD_MANAGER_H
#define KINETRA_MOD_MANAGER_H

#ifdef _WIN32
#pragma once
#endif

#include "kinetra_lua.h"
#include "tier1/utlstring.h"
#include "tier1/utlvector.h"

struct KinetraModEntry_t
{
	CUtlString					name;
	bool						bIsDirectory;
	bool						bEnabled;
	CUtlVector<CUtlString>		vecScripts;
};

struct KinetraWatchedFile_t
{
	CUtlString					path;
	long						fileTime;
};

typedef void (*KinetraRegisterExportsFn_t)( CKinetraLuaState &lua );

//-----------------------------------------------------------------------------
// Purpose: Discovers, loads, and hot-reloads Lua mods from <mod_base>/mods/.
//-----------------------------------------------------------------------------
class CKinetraModManager
{
public:
	CKinetraModManager();
	~CKinetraModManager();

	void						Init( KinetraLuaRealm_t eRealm, KinetraRegisterExportsFn_t pfnRegisterExports );
	void						Shutdown();

	bool						EnsureModsDirectoryExists();
	int							ReloadMods( const char *pszReason = "manual" );
	void						CheckForHotReload( double flRealTime, bool bForce = false );

	int							GetLoadedModCount() const;
	const CUtlVector<KinetraModEntry_t *> &GetLoadedMods() const { return m_LoadedMods; }
	const CUtlVector<KinetraWatchedFile_t> &GetWatchedFiles() const { return m_WatchedFiles; }
	int							GetReloadGeneration() const { return m_nReloadGeneration; }

	void						SetModEnabled( const char *pszModName, bool bEnabled );
	bool						IsModEnabled( const char *pszModName ) const;

	CKinetraLuaState			&GetLuaState() { return m_Lua; }
	const CKinetraLuaState		&GetLuaState() const { return m_Lua; }

private:
	void						ScanModsDirectory( CUtlVector<KinetraModEntry_t *> &outMods, CUtlVector<KinetraWatchedFile_t> &outWatched ) const;
	void						CollectWatchedLuaFilesRecursive( const char *pszDir, int nDepth, CUtlVector<KinetraWatchedFile_t> &outWatched ) const;
	bool						HaveWatchedFilesChanged( const CUtlVector<KinetraModEntry_t *> &newMods, const CUtlVector<KinetraWatchedFile_t> &newWatched ) const;
	void						GetPrimaryModBasePath( char *pszOut, int nOutSize ) const;

	CKinetraLuaState			m_Lua;
	KinetraLuaRealm_t			m_eRealm;
	KinetraRegisterExportsFn_t	m_pfnRegisterExports;

	CUtlVector<KinetraModEntry_t *>	m_LoadedMods;
	CUtlVector<KinetraWatchedFile_t>	m_WatchedFiles;
	CUtlVector<CUtlString>				m_DisabledMods;

	double						m_flLastPollTime;
	int							m_nReloadGeneration;
	bool						m_bInitialized;
};

#endif // KINETRA_MOD_MANAGER_H
