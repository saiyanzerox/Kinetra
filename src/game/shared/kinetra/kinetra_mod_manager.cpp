//========= Kinetra Project, Copyright SaiyanZeroX. All rights reserved. ============//
//
// Purpose: Runtime mods/ directory management, discovery, and hot-reload.
//
//=============================================================================//

#include "cbase.h"
#include "kinetra_mod_manager.h"
#include "filesystem.h"
#include <stdlib.h>

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

static const double KINETRA_HOT_RELOAD_POLL_INTERVAL = 1.0;

static bool EndsWithLuaExtension( const char *pszFileName )
{
	if ( !pszFileName )
		return false;

	const char *pszExt = V_GetFileExtension( pszFileName );
	return ( pszExt && V_stricmp( pszExt, "lua" ) == 0 );
}

static int CompareModEntries( KinetraModEntry_t * const *a, KinetraModEntry_t * const *b )
{
	return V_stricmp( (*a)->name.Get(), (*b)->name.Get() );
}

static int CompareWatchedFiles( const KinetraWatchedFile_t *a, const KinetraWatchedFile_t *b )
{
	return V_stricmp( a->path.Get(), b->path.Get() );
}

CKinetraModManager::CKinetraModManager()
	: m_eRealm( KINETRA_REALM_CLIENT )
	, m_pfnRegisterExports( NULL )
	, m_flLastPollTime( 0.0 )
	, m_nReloadGeneration( 0 )
	, m_bInitialized( false )
{
}

CKinetraModManager::~CKinetraModManager()
{
	Shutdown();
}

void CKinetraModManager::Init( KinetraLuaRealm_t eRealm, KinetraRegisterExportsFn_t pfnRegisterExports )
{
	m_eRealm = eRealm;
	m_pfnRegisterExports = pfnRegisterExports;
	m_flLastPollTime = Plat_FloatTime();
	m_bInitialized = true;
}

void CKinetraModManager::Shutdown()
{
	m_Lua.Shutdown();
	m_LoadedMods.PurgeAndDeleteElements();
	m_WatchedFiles.RemoveAll();
	m_bInitialized = false;
}

void CKinetraModManager::GetPrimaryModBasePath( char *pszOut, int nOutSize ) const
{
	if ( !pszOut || nOutSize <= 0 )
		return;

	pszOut[0] = '\0';
	if ( !filesystem )
		return;

	char szSearchPaths[4096];
	szSearchPaths[0] = '\0';
	filesystem->GetSearchPath( "MOD_WRITE", false, szSearchPaths, sizeof( szSearchPaths ) );
	if ( !szSearchPaths[0] )
	{
		filesystem->GetSearchPath( "MOD", false, szSearchPaths, sizeof( szSearchPaths ) );
	}

	if ( szSearchPaths[0] )
	{
		// Take the first search path entry (delimited by ';').
		char *pszSep = V_strchr( szSearchPaths, ';' );
		if ( pszSep )
		{
			*pszSep = '\0';
		}
		V_strncpy( pszOut, szSearchPaths, nOutSize );
		V_StripTrailingSlash( pszOut );
	}
}

bool CKinetraModManager::EnsureModsDirectoryExists()
{
	if ( !filesystem )
		return false;

	if ( filesystem->IsDirectory( "mods", "MOD" ) )
		return true;

	filesystem->CreateDirHierarchy( "mods", "MOD_WRITE" );
	if ( !filesystem->IsDirectory( "mods", "MOD" ) )
	{
		filesystem->CreateDirHierarchy( "mods", "MOD" );
	}

	const bool bExists = filesystem->IsDirectory( "mods", "MOD" );
	char szBasePath[MAX_PATH];
	GetPrimaryModBasePath( szBasePath, sizeof( szBasePath ) );

	if ( bExists )
	{
		Msg( "[Kinetra/%s] Created runtime mods directory: %s\\mods\n",
			( m_eRealm == KINETRA_REALM_SERVER ) ? "Server" : "Client",
			szBasePath[0] ? szBasePath : "<mod>" );
	}
	else
	{
		Warning( "[Kinetra/%s] Failed to create runtime mods directory under %s\n",
			( m_eRealm == KINETRA_REALM_SERVER ) ? "Server" : "Client",
			szBasePath[0] ? szBasePath : "<mod>" );
	}

	return bExists;
}

void CKinetraModManager::CollectWatchedLuaFilesRecursive( const char *pszDir, int nDepth, CUtlVector<KinetraWatchedFile_t> &outWatched ) const
{
	if ( !filesystem || !pszDir || nDepth > 4 )
		return;

	char szPattern[MAX_PATH];
	V_snprintf( szPattern, sizeof( szPattern ), "%s/*", pszDir );

	FileFindHandle_t hFind = FILESYSTEM_INVALID_FIND_HANDLE;
	const char *pszEntry = filesystem->FindFirstEx( szPattern, "MOD", &hFind );
	while ( pszEntry )
	{
		if ( V_strcmp( pszEntry, "." ) != 0 && V_strcmp( pszEntry, ".." ) != 0 )
		{
			char szChildPath[MAX_PATH];
			V_snprintf( szChildPath, sizeof( szChildPath ), "%s/%s", pszDir, pszEntry );

			if ( filesystem->FindIsDirectory( hFind ) )
			{
				CollectWatchedLuaFilesRecursive( szChildPath, nDepth + 1, outWatched );
			}
			else if ( EndsWithLuaExtension( pszEntry ) )
			{
				KinetraWatchedFile_t watched;
				watched.path = szChildPath;
				watched.fileTime = filesystem->GetFileTime( szChildPath, "MOD" );
				outWatched.AddToTail( watched );
			}
		}

		pszEntry = filesystem->FindNext( hFind );
	}

	if ( hFind != FILESYSTEM_INVALID_FIND_HANDLE )
	{
		filesystem->FindClose( hFind );
	}
}

void CKinetraModManager::ScanModsDirectory( CUtlVector<KinetraModEntry_t *> &outMods, CUtlVector<KinetraWatchedFile_t> &outWatched ) const
{
	outMods.PurgeAndDeleteElements();
	outWatched.RemoveAll();

	if ( !filesystem || !filesystem->IsDirectory( "mods", "MOD" ) )
		return;

	FileFindHandle_t hFind = FILESYSTEM_INVALID_FIND_HANDLE;
	const char *pszEntry = filesystem->FindFirstEx( "mods/*", "MOD", &hFind );
	while ( pszEntry )
	{
		if ( V_strcmp( pszEntry, "." ) != 0 && V_strcmp( pszEntry, ".." ) != 0 )
		{
			char szRelative[MAX_PATH];
			V_snprintf( szRelative, sizeof( szRelative ), "mods/%s", pszEntry );

			if ( filesystem->FindIsDirectory( hFind ) )
			{
				char szShared[MAX_PATH], szInit[MAX_PATH], szClient[MAX_PATH], szServer[MAX_PATH];
				V_snprintf( szShared, sizeof( szShared ), "%s/shared.lua", szRelative );
				V_snprintf( szInit, sizeof( szInit ), "%s/init.lua", szRelative );
				V_snprintf( szClient, sizeof( szClient ), "%s/client.lua", szRelative );
				V_snprintf( szServer, sizeof( szServer ), "%s/server.lua", szRelative );

				const bool bHasShared = filesystem->FileExists( szShared, "MOD" );
				const bool bHasInit = filesystem->FileExists( szInit, "MOD" );
				const bool bHasClient = filesystem->FileExists( szClient, "MOD" );
				const bool bHasServer = filesystem->FileExists( szServer, "MOD" );

				if ( bHasShared || bHasInit || bHasClient || bHasServer )
				{
					KinetraModEntry_t *pMod = new KinetraModEntry_t;
					pMod->name = pszEntry;
					pMod->bIsDirectory = true;
					pMod->bEnabled = IsModEnabled( pszEntry );

					if ( bHasShared )
					{
						pMod->vecScripts.AddToTail( CUtlString( szShared ) );
					}
					if ( bHasInit )
					{
						pMod->vecScripts.AddToTail( CUtlString( szInit ) );
					}
					if ( m_eRealm == KINETRA_REALM_CLIENT && bHasClient )
					{
						pMod->vecScripts.AddToTail( CUtlString( szClient ) );
					}
					if ( m_eRealm == KINETRA_REALM_SERVER && bHasServer )
					{
						pMod->vecScripts.AddToTail( CUtlString( szServer ) );
					}

					outMods.AddToTail( pMod );
				}

				// Watch all .lua files inside the folder so module edits trigger hot-reload.
				CollectWatchedLuaFilesRecursive( szRelative, 1, outWatched );
			}
			else if ( EndsWithLuaExtension( pszEntry ) )
			{
				KinetraModEntry_t *pMod = new KinetraModEntry_t;
				pMod->name = pszEntry;
				pMod->bIsDirectory = false;
				pMod->bEnabled = IsModEnabled( pszEntry );
				pMod->vecScripts.AddToTail( CUtlString( szRelative ) );
				outMods.AddToTail( pMod );

				KinetraWatchedFile_t watched;
				watched.path = szRelative;
				watched.fileTime = filesystem->GetFileTime( szRelative, "MOD" );
				outWatched.AddToTail( watched );
			}
		}

		pszEntry = filesystem->FindNext( hFind );
	}

	if ( hFind != FILESYSTEM_INVALID_FIND_HANDLE )
	{
		filesystem->FindClose( hFind );
	}

	outMods.Sort( CompareModEntries );
	outWatched.Sort( CompareWatchedFiles );
}

bool CKinetraModManager::HaveWatchedFilesChanged( const CUtlVector<KinetraModEntry_t *> &newMods, const CUtlVector<KinetraWatchedFile_t> &newWatched ) const
{
	if ( newMods.Count() != m_LoadedMods.Count() )
		return true;

	for ( int i = 0; i < newMods.Count(); ++i )
	{
		if ( V_stricmp( newMods[i]->name.Get(), m_LoadedMods[i]->name.Get() ) != 0 )
			return true;
		if ( newMods[i]->bIsDirectory != m_LoadedMods[i]->bIsDirectory )
			return true;
	}

	if ( newWatched.Count() != m_WatchedFiles.Count() )
		return true;

	for ( int i = 0; i < newWatched.Count(); ++i )
	{
		if ( V_stricmp( newWatched[i].path.Get(), m_WatchedFiles[i].path.Get() ) != 0 )
			return true;
		if ( newWatched[i].fileTime != m_WatchedFiles[i].fileTime )
			return true;
	}

	return false;
}

int CKinetraModManager::ReloadMods( const char *pszReason )
{
	if ( !m_bInitialized )
		return 0;

	EnsureModsDirectoryExists();

	CUtlVector<KinetraModEntry_t *> discoveredMods;
	CUtlVector<KinetraWatchedFile_t> discoveredWatched;
	ScanModsDirectory( discoveredMods, discoveredWatched );

	m_LoadedMods.PurgeAndDeleteElements();
	m_LoadedMods.AddVectorToTail( discoveredMods );
	m_WatchedFiles.RemoveAll();
	m_WatchedFiles.AddVectorToTail( discoveredWatched );

	if ( !m_Lua.Init( m_eRealm ) )
		return 0;

	// Allow require("modname.subfile") to resolve inside <mod_base>/mods/.
	char szBasePath[MAX_PATH];
	GetPrimaryModBasePath( szBasePath, sizeof( szBasePath ) );
	if ( szBasePath[0] )
	{
		char szLuaPathPattern[MAX_PATH * 2];
		V_snprintf( szLuaPathPattern, sizeof( szLuaPathPattern ),
			"%s\\mods\\?.lua;%s\\mods\\?\\init.lua", szBasePath, szBasePath );
		m_Lua.AppendPackagePath( szLuaPathPattern );
	}

	if ( m_pfnRegisterExports )
	{
		m_pfnRegisterExports( m_Lua );
	}

	m_Lua.SetLoadedModCount( GetLoadedModCount() );

	int nScriptsExecuted = 0;
	for ( int i = 0; i < m_LoadedMods.Count(); ++i )
	{
		const KinetraModEntry_t *pMod = m_LoadedMods[i];
		if ( !pMod->bEnabled )
			continue;

		for ( int j = 0; j < pMod->vecScripts.Count(); ++j )
		{
			if ( m_Lua.ExecuteFile( pMod->vecScripts[j].Get() ) )
			{
				++nScriptsExecuted;
			}
		}
	}

	++m_nReloadGeneration;
	m_flLastPollTime = Plat_FloatTime();

	Msg( "[Kinetra/%s] Loaded %d/%d mod(s) (%d script(s) executed, reason: %s)\n",
		m_Lua.GetRealmName(),
		GetLoadedModCount(),
		m_LoadedMods.Count(),
		nScriptsExecuted,
		pszReason ? pszReason : "unknown" );

	return GetLoadedModCount();
}

int CKinetraModManager::GetLoadedModCount() const
{
	int nCount = 0;
	for ( int i = 0; i < m_LoadedMods.Count(); ++i )
	{
		if ( m_LoadedMods[i]->bEnabled )
		{
			++nCount;
		}
	}
	return nCount;
}

void CKinetraModManager::SetModEnabled( const char *pszModName, bool bEnabled )
{
	if ( !pszModName || !pszModName[0] )
		return;

	for ( int i = m_DisabledMods.Count() - 1; i >= 0; --i )
	{
		if ( V_stricmp( m_DisabledMods[i].Get(), pszModName ) == 0 )
		{
			if ( bEnabled )
			{
				m_DisabledMods.Remove( i );
			}
			return;
		}
	}

	if ( !bEnabled )
	{
		m_DisabledMods.AddToTail( CUtlString( pszModName ) );
	}
}

bool CKinetraModManager::IsModEnabled( const char *pszModName ) const
{
	if ( !pszModName || !pszModName[0] )
		return true;

	for ( int i = 0; i < m_DisabledMods.Count(); ++i )
	{
		if ( V_stricmp( m_DisabledMods[i].Get(), pszModName ) == 0 )
			return false;
	}
	return true;
}

void CKinetraModManager::CheckForHotReload( double flRealTime, bool bForce )
{
	if ( !m_bInitialized || !filesystem )
		return;

	if ( !bForce && ( flRealTime - m_flLastPollTime ) < KINETRA_HOT_RELOAD_POLL_INTERVAL )
		return;

	m_flLastPollTime = flRealTime;

	// If someone deleted mods/ at runtime, recreate it cleanly.
	if ( !filesystem->IsDirectory( "mods", "MOD" ) )
	{
		ReloadMods( "mods-dir-restored" );
		return;
	}

	CUtlVector<KinetraModEntry_t *> newMods;
	CUtlVector<KinetraWatchedFile_t> newWatched;
	ScanModsDirectory( newMods, newWatched );

	const bool bChanged = HaveWatchedFilesChanged( newMods, newWatched );
	newMods.PurgeAndDeleteElements();

	if ( bChanged )
	{
		ReloadMods( "hot-reload" );
	}
}
