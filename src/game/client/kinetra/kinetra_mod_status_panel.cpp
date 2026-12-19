//========= Kinetra Project, Copyright SaiyanZeroX. All rights reserved. ============//
//
// Purpose: Minimal fallback status indicator showing loaded Kinetra mod count.
//
//=============================================================================//

#include "cbase.h"
#include "kinetra_mod_status_panel.h"
#include "kinetra_lua_client.h"
#include <vgui_controls/Panel.h>
#include <vgui_controls/Controls.h>
#include <vgui/IVGui.h>
#include <vgui/ISurface.h>
#include <vgui/IScheme.h>
#include <vgui/IPanel.h>
#include <vgui/ILocalize.h>
#include "VGuiMatSurface/IMatSystemSurface.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

static ConVar cl_kinetra_mod_status( "cl_kinetra_mod_status", "1", FCVAR_ARCHIVE, "Draw minimal Kinetra mod loader status indicator (0 = off, 1 = on)." );

class CKinetraModStatusPanel : public vgui::Panel
{
	DECLARE_CLASS_SIMPLE( CKinetraModStatusPanel, vgui::Panel );

public:
	CKinetraModStatusPanel( vgui::VPANEL parent );
	virtual ~CKinetraModStatusPanel();

	virtual void	ApplySchemeSettings( vgui::IScheme *pScheme ) OVERRIDE;
	virtual void	Paint() OVERRIDE;
	virtual void	OnTick() OVERRIDE;

	bool			ShouldDraw() const;

protected:
	MESSAGE_FUNC_INT_INT( OnScreenSizeChanged, "OnScreenSizeChanged", oldwide, oldtall );

private:
	void			UpdateBounds();
	void			FormatStatusText( char *pszOut, int nOutSize ) const;

	vgui::HFont		m_hFont;
	int				m_nLastCount;
};

CKinetraModStatusPanel::CKinetraModStatusPanel( vgui::VPANEL parent )
	: BaseClass( NULL, "CKinetraModStatusPanel" )
	, m_hFont( 0 )
	, m_nLastCount( -1 )
{
	SetParent( parent );
	SetVisible( ShouldDraw() );
	SetCursor( null );
	SetMouseInputEnabled( false );
	SetKeyBoardInputEnabled( false );
	SetPaintBackgroundEnabled( false );

	UpdateBounds();
	vgui::ivgui()->AddTickSignal( GetVPanel(), 250 );
}

CKinetraModStatusPanel::~CKinetraModStatusPanel()
{
}

void CKinetraModStatusPanel::OnScreenSizeChanged( int iOldWide, int iOldTall )
{
	BaseClass::OnScreenSizeChanged( iOldWide, iOldTall );
	UpdateBounds();
}

void CKinetraModStatusPanel::ApplySchemeSettings( vgui::IScheme *pScheme )
{
	BaseClass::ApplySchemeSettings( pScheme );
	m_hFont = pScheme->GetFont( "DefaultFixedOutline" );
	if ( !m_hFont )
	{
		m_hFont = pScheme->GetFont( "Default" );
	}
	UpdateBounds();
}

void CKinetraModStatusPanel::FormatStatusText( char *pszOut, int nOutSize ) const
{
	const int nCount = KinetraLuaClient().GetLoadedModCount();
	if ( nCount == 1 )
	{
		V_snprintf( pszOut, nOutSize, "1 mod loaded" );
	}
	else
	{
		V_snprintf( pszOut, nOutSize, "%d mods loaded", nCount );
	}
}

void CKinetraModStatusPanel::UpdateBounds()
{
	char szText[64];
	FormatStatusText( szText, sizeof( szText ) );

	int textW = 140;
	int textH = 16;
	if ( m_hFont && g_pVGuiLocalize )
	{
		wchar_t wszText[64];
		g_pVGuiLocalize->ConvertANSIToUnicode( szText, wszText, sizeof( wszText ) );
		vgui::surface()->GetTextSize( m_hFont, wszText, textW, textH );
	}

	const int padX = 10;
	const int padY = 5;
	const int boxW = textW + padX * 2;
	const int boxH = textH + padY * 2;

	SetPos( 12, 12 );
	SetSize( boxW, boxH );
}

bool CKinetraModStatusPanel::ShouldDraw() const
{
	return cl_kinetra_mod_status.GetBool();
}

void CKinetraModStatusPanel::OnTick()
{
	// Ensure hot-reload polling also runs while sitting on the main menu.
	KinetraLuaClient().Update( 0.0f );

	const bool bVisible = ShouldDraw();
	if ( IsVisible() != bVisible )
	{
		SetVisible( bVisible );
	}

	const int nCount = KinetraLuaClient().GetLoadedModCount();
	if ( nCount != m_nLastCount )
	{
		m_nLastCount = nCount;
		UpdateBounds();
	}
}

void CKinetraModStatusPanel::Paint()
{
	if ( !m_hFont )
		return;

	int wide = 0, tall = 0;
	GetSize( wide, tall );

	// Subtle dark badge with thin border so it remains legible on menu and HUD.
	vgui::surface()->DrawSetColor( 16, 20, 26, 185 );
	vgui::surface()->DrawFilledRect( 0, 0, wide, tall );

	const int nCount = KinetraLuaClient().GetLoadedModCount();
	if ( nCount > 0 )
	{
		vgui::surface()->DrawSetColor( 90, 200, 120, 210 );
	}
	else
	{
		vgui::surface()->DrawSetColor( 130, 145, 165, 160 );
	}
	vgui::surface()->DrawOutlinedRect( 0, 0, wide, tall );

	char szText[64];
	FormatStatusText( szText, sizeof( szText ) );

	const unsigned char r = ( nCount > 0 ) ? 170 : 215;
	const unsigned char g = ( nCount > 0 ) ? 245 : 220;
	const unsigned char b = ( nCount > 0 ) ? 185 : 230;

	g_pMatSystemSurface->DrawColoredText( m_hFont, 10, 5, r, g, b, 255, "%s", szText );
}

class CKinetraModStatusPanelInterface : public IKinetraModStatusPanel
{
private:
	CKinetraModStatusPanel *m_pPanel;

public:
	CKinetraModStatusPanelInterface() : m_pPanel( NULL ) {}

	virtual void Create( vgui::VPANEL parent ) OVERRIDE
	{
		if ( !m_pPanel )
		{
			m_pPanel = new CKinetraModStatusPanel( parent );
		}
	}

	virtual void Destroy( void ) OVERRIDE
	{
		if ( m_pPanel )
		{
			m_pPanel->SetParent( static_cast<vgui::Panel *>( NULL ) );
			m_pPanel->MarkForDeletion();
			m_pPanel = NULL;
		}
	}
};

static CKinetraModStatusPanelInterface g_KinetraModStatusPanel;
IKinetraModStatusPanel *kinetramodstatus = &g_KinetraModStatusPanel;
