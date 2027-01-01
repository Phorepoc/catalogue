// Copyright The Phorepoc Authors
// SPDX-License-Identifier: AGPL-3.0-only

// pheui.h -- OURS: Catalogue's own full-screen view. One CCoeControl that draws everything itself (CWindowGc, through an
// off-screen bitmap, so nothing flickers): a header, a list of fixed-height rows with kinetic touch scrolling and key
// navigation, and a simple details page. No list box, no Qt. The geometry is a 360x640 design scaled by the screen size.
#ifndef PHEUI_H
#define PHEUI_H

#include <coecntrl.h>
#include <e32base.h>
#include <fbs.h>
#include <bitdev.h>
#include <bitstd.h>

class CPheCatalogueView;

// What the view asks of the application.
class MPheCatalogueUi
	{
public:
	virtual void UiOpen(TInt aRow) = 0;          // a row was tapped / chosen
	virtual void UiAction(TInt aRow) = 0;        // the details button (install / update)
	virtual void UiBack() = 0;                   // back from the details page
	virtual void UiRetry() = 0;                  // "Try again" after a failed load
	virtual void UiFirstPaint() = 0;             // the first real frame is on the screen
	virtual void UiIconWanted() = 0;             // an icon may be loaded now (the list stopped, rows were added)
	virtual void UiExit() = 0;                   // the toolbar's exit button / right softkey on the root page
	virtual void UiOptions() = 0;                // the toolbar's options button / left softkey: the Options menu
	// the Sources page
	virtual void UiSourceToggleDefault() = 0;    // the Phorepoc index's switch
	virtual void UiSourceRemove(TInt aSource) = 0;   // Remove on an added source (0-based among the added ones)
	virtual void UiSourceAdd() = 0;              // "Add source"
	virtual void UiVersion(TInt aRow) = 0;       // a row of the Previous versions page (the Sources page's EVersion rows)
	// the toolbar's tabs: the application decides which rows each one shows (all / categories / search / installed)
	virtual void UiTab(TInt aTab) = 0;           // a tab was chosen (0 Home, 1 Categories, 2 Search, 3 My apps); chosen again = its start
	virtual void UiTabBack() = 0;
	virtual void UiOpenApp() = 0;                // the details page's Open: start the installed app
	virtual void UiUninstall() = 0;              // the details page's bin: remove the installed package                // back on a tab page (a category's apps -> the categories, anything else -> Home)
	};

// One row of the Sources page.
class TPheSrc
	{
public:
	enum TKind { EDefault, EUser, EAdd, EVersion };   // EVersion: a row of an app's Previous versions page (a chevron)
	TKind iKind;
	HBufC* iTitle;
	HBufC* iInfo;
	TBool iOn;              // EDefault: the switch
	TBool iEnabled;         // EDefault: the switch can be turned (there is another source)
	};

class TPheRow
	{
public:
	enum TState { EFree, EInstalled, EUpdate, EPlain };   // EPlain: a group row (a category): the name, a count, a chevron
	enum TIcon { ENone, ELoading, EReady, EFailed };
	HBufC* iName;
	HBufC* iInfo;
	HBufC* iTag;
	HBufC8* iIconUrl;
	TInt iState;
	TInt iIconState;
	CFbsBitmap* iIcon;
	CFbsBitmap* iMask;
	};

// One picture of an app's page.
class TPheShot
	{
public:
	HBufC8* iUrl;
	TInt iState;                // TPheRow::TIcon
	CFbsBitmap* iPicture;       // at the strip's height
	};

class CPheCatalogueView : public CCoeControl
	{
public:
	enum TMode { EList, EDetails, ESources };
	enum TLoad { ELoading, EReady, EFailed };

	static CPheCatalogueView* NewL(const TRect& aRect, MPheCatalogueUi& aUi);
	~CPheCatalogueView();

	// ---- the list's data (filled by the application, a few rows at a time)
	void ClearRows();
	void ResetScroll();                             // offset (int + float), list place and fling back to the top
	void AddRowL(const TDesC& aName, const TDesC& aInfo, const TDesC& aTag, TInt aState, const TDesC8& aIconUrl);
	void UpdateRow(TInt aRow, TInt aState);
	TInt RowCount() const { return iRows.Count(); }
	void SetPage(const TDesC& aTitle, const TDesC& aEmpty);   // the list's header and what it says with no rows
	void SetHome(TBool aHome);  // Home: the welcome banner replaces the title; elsewhere the left bar button is Back
	void SelectTab(TInt aTab);                      // light a tab without asking the application (it already switched)
	void SetLoad(TLoad aLoad, const TDesC& aMessage);   // ELoading with rows = the small header spinner
	void Redraw();
	TInt Generation() const { return iGeneration; }
	TInt Offset() const { return iOffset; }
	void SetOffset(TInt aOffset) { ScrollTo(aOffset); }

	// ---- the details page
	void ShowDetailsL(TInt aRow, const TDesC& aTitle, const TDesC& aMeta, const TDesC& aBody, const TDesC& aButton, TBool aButtonOn);
	void SetDetailsStatus(const TDesC& aStatus, TBool aError, TInt aProgress);   // aProgress -1 = no bar, else 0..1000
	void SetDetailsButton(const TDesC& aButton, TBool aEnabled);
	void SetDetailsExtras(TBool aOpen, TBool aRemove);   // the Open button and the bin under the main button
	void ClearShots();                              // the page's pictures: cleared, then added, before ShowDetailsL
	void AddShotL(const TDesC8& aUrl);
	TBool CloseShot();                              // back from a picture over the whole view (EFalse: none was open)
	void SetUpdateCount(TInt aCount);               // the Updates tab's badge (shown above 0)
	enum { KProgressBusy = -2 };                    // SetDetailsStatus: an indeterminate (moving) bar
	void ShowList();
	TMode Mode() const { return iMode; }

	// ---- the Sources page (the application fills the rows, then shows it; ShowSources keeps the list's place for ShowList)
	void ClearSources();
	void AddSourceRowL(TPheSrc::TKind aKind, const TDesC& aTitle, const TDesC& aInfo, TBool aOn, TBool aEnabled);
	void ShowSources();
	void SetSourcesTitle(const TDesC& aTitle);   // the page's header ("" = "Sources"): the same page lists an app's versions
	void SetSourcesStatus(const TDesC& aStatus, TBool aError);   // one line under the rows ("" = none)
	TInt Tab() const { return iTab; }
	TInt DetailsRow() const { return iDetailRow; }

	// ---- icons (the loader's side)
	TBool Moving() const;
	TInt PickIconRow() const;                       // the nearest row that wants an icon, or -1
	enum { KPageIcon = 0xf000, KShotRow = 0x10000, KFullRow = 0x20000 };   // "rows" of the loader: the icon of the open
	                                                // page, a picture of its strip, the large one
	static TBool IsShot(TInt aRow) { return aRow >= KShotRow; }
	TInt GenerationOf(TInt aRow) const;
	TBool Wants(TInt aRow, TInt aGeneration) const;
	TSize ShotSize(TInt aRow, const TSize& aSource) const;
	void SetShot(TInt aRow, CFbsBitmap* aPicture);  // takes ownership
	const TDesC8& RowIconUrl(TInt aRow) const;
	void SetIcon(TInt aRow, CFbsBitmap* aIcon, CFbsBitmap* aMask);   // takes ownership
	void MarkIcon(TInt aRow, TInt aState);
	void EvictFarIcons();
	TSize IconSize(TInt aRow) const { const TInt px = aRow == KPageIcon ? Sc(96) : iIconPx; return TSize(px, px); }

private:
	CPheCatalogueView(MPheCatalogueUi& aUi) : iUi(aUi) {}
	void ConstructL(const TRect& aRect);
	// CCoeControl
	void SizeChanged();
	void Draw(const TRect& aRect) const;
	void HandlePointerEventL(const TPointerEvent& aEvent);
	TKeyResponse OfferKeyEventL(const TKeyEvent& aKey, TEventCode aType);

	// geometry
	TInt Sc(TInt aV) const { return (aV * iScale + 128) >> 8; }
	void LayoutL();
	TInt ContentHeight() const;
	TInt MaxOffset() const;
	TInt ListTop() const { return iHeaderH; }
	TInt ViewH() const { return Rect().Height() - iBarH; }   // the content area: above the toolbar
	TInt RowAt(TInt aY) const;                      // the row under a view y, or -1
	void ScrollTo(TInt aOffset);
	void EnsureVisible(TInt aRow);
	TInt ListPad() const { return iMode == EList ? iPad : 0; }   // the banner above the first row
	void DrawBanner(TInt aY);
	void LoadBanner();
	TBool AtRoot() const { return iMode == EList && iTab == 0 && iHome; }
	TInt Stride() const { return iMode == ESources ? iSrcRowH : iRowH; }   // the row height of the page shown

	// drawing
	void Render();
	void RenderList();
	void RenderDetails();
	void RenderSources();
	void DrawSourceRow(TInt aRow, TInt aY, TBool aPressed);
	void DrawSwitch(const TRect& aRect, TBool aOn, TBool aEnabled, TBool aPressed);
	void SourceAction(TInt aRow, TInt aX);         // a tap (aX >= 0) or the Enter key (aX < 0) on a row
	TBool InRemoveZone(TInt aX) const { return aX >= Rect().Width() - iSrcZoneW; }
	TInt SrcCount() const { return iSrc.Count(); }
	void DrawHeader(const TDesC& aTitle);
	void DrawBar();
	void DrawBarIcon(TInt aKind, const TPoint& aCentre, TRgb aColour);
	TInt BarCell(const TPoint& aPos) const;         // 0 = back/exit, 1..4 = the tabs, 5 = options, -1 = not on the bar
	void BarAction(TInt aCell);
	void SetTab(TInt aTab);
	void DrawRow(TInt aRow, TInt aY, TBool aPressed);
	void DrawSpinner(const TPoint& aCentre, TInt aRadius);
	void DrawButton(const TRect& aRect, const TDesC& aLabel, TBool aEnabled);
	void DrawProgress(const TRect& aRect, TInt aPermille);
	void DrawBin(const TRect& aRect, TBool aPressed);
	// the pictures (pheshots.cpp)
	void DrawShots(TInt& aY);
	void RenderShot();
	TInt ShotHeight() const;
	TInt ShotWidth(TInt aIndex) const;
	TInt ShotLeft(TInt aIndex) const;
	TInt ShotAt(const TPoint& aPos) const;
	void ScrollShots(TInt aX);
	void SelectShot(TInt aStep);
	TBool TickShots(TInt aMs);
	void OpenShot(TInt aIndex);
	void StepShot(TInt aStep);
	void ShotPointer(const TPointerEvent& aEvent);
	TInt PickShot() const;
	void MarkShot(TInt aRow, TInt aState);
	void DrawBadge(const TPoint& aCentre, TInt aCount);
	void DrawEmpty(const TDesC& aMessage, TBool aError, TBool aButton);
	TInt WrappedLines(const TDesC& aText, const CFont& aFont, TInt aWidth) const;
	void DrawWrapped(const TDesC& aText, const CFont& aFont, TInt aX, TInt& aY, TInt aWidth, TRgb aColour);
	void Text(const TDesC& aText, const CFont& aFont, TInt aX, TInt aBaseline, TRgb aColour);
	void TextClipped(const TDesC& aText, const CFont& aFont, TInt aX, TInt aBaseline, TInt aMaxW, TRgb aColour);
	void FillGradient(const TRect& aRect, TRgb aTop, TRgb aBottom);
	CFont* MakeFont(TInt aPixels, TBool aBold);

	// motion
	static TInt TickCb(TAny* aSelf);
	void Tick();
	void StartTicking();
	TInt NowMs() const;
	void PointerDown(const TPoint& aPos);
	void PointerDrag(const TPoint& aPos);
	void PointerUp(const TPoint& aPos);
	void ClearRow(TPheRow* aRow);

	MPheCatalogueUi& iUi;
	RPointerArray<TPheRow> iRows;
	RPointerArray<TPheSrc> iSrc;
	HBufC* iSrcStatus;
	HBufC* iSrcTitle;           // the Sources page's header when it lists an app's versions
	TBool iSrcStatusError;
	TInt iSrcRowH, iSrcZoneW;   // the Sources page's row height and the width of its Remove zone
	TInt iGeneration;
	TMode iMode;
	TLoad iLoad;
	HBufC* iLoadMsg;
	HBufC* iPageTitle;          // the list's header ("Catalogue" when unset)
	HBufC* iPageEmpty;          // the list's text when it has no rows

	// geometry (pixels)
	TInt iScale;                // x256
	TInt iBarH;                 // the toolbar's height
	TInt iTab;                  // 0 Home, 1 Categories, 2 Search, 3 My apps, 4 Updates
	TInt iUpdateCount;          // the Updates tab's badge
	TInt iBusyPhase;            // the indeterminate bar's position, 0..999
	TInt iBarDown;              // the toolbar cell under the finger, or -1
	TInt iHeaderH, iRowH, iIconPx, iMargin, iDividerCount;
	CFont* iFTitle;             // 22
	CFont* iFInfo;              // 18
	CFont* iFSmall;             // 15
	CFont* iFHeader;            // 26 bold
	CFont* iFButton;
	CFont* iFWelcome;           // the banner's welcome line, 22 bold
	CFont* iFWelcomeSub;        // its subline, 16
	CFont* iFWelcomeSmall;      // the welcome line when it wraps (portrait), 20 bold (its subline then uses iFSmall)
	TInt iAscTitle, iAscInfo, iAscSmall, iAscHeader;

	// off-screen frame
	CFbsBitmap* iFrame;
	CFbsBitmapDevice* iFrameDev;
	CFbsBitGc* iFrameGc;
	// what Draw shows: a finished copy of iFrame. WSERV replays Draw's BitBlt whenever another window over ours redraws
	// (the WLAN 'connecting' note over the header), reading the bitmap AS IT IS THEN -- a half-rendered iFrame showed
	// the page colour where the header and toolbar belong (flashes while flinging during the start-up refresh)
	CFbsBitmap* iShown;
	CFbsBitmapDevice* iShownDev;
	CFbsBitGc* iShownGc;
	TBool iPainted;
	TBool iHome;                // the Home page (the root: X closes the app)
	HBufC* iWelcome;            // the banner's text (phestore.loc: qtn_phestore_welcome / _sub), drawn beside the art
	HBufC* iWelcomeSub;
	CFbsBitmap* iBannerBmp[2];  // the banner art: portrait 360x130, landscape 640x130 (scaled to the width)
	TInt iPad;                  // the banner's height below the header line (0 = none)
	TInt64 iPerfR, iPerfD;      // the frame cost log (Redraw)
	TInt iPerfRMax, iPerfDMax, iPerfN;

	// scrolling
	TInt iOffset;               // pixels scrolled down (list or details)
	TReal iOffsetF;
	TInt iDContentH;
	TInt iSpinAcc;
	TBool iCaught;
	TInt iListOffset;           // the list's offset while the details page is shown
	TReal iVelocity;            // px/s
	TBool iFling;
	CPeriodic* iTimer;
	TInt iLastTick;
	TInt iSpin;

	// touch
	TBool iDown, iDragging, iShowPressed, iFlash;
	TPoint iDownPos, iLastPos;
	TInt iDownTime;
	TInt iDownOffset;
	TInt iPressRow;
	TInt iSamples[8][2];        // (ms, y) of the last moves, for the flick velocity
	TInt iSampleCount;
	TInt iFlashUntil;

	// keys
	TInt iSel;
	TBool iSelShown;

	// details
	TInt iDetailRow;
	HBufC* iDTitle;
	HBufC* iDMeta;
	HBufC* iDBody;
	HBufC* iDButton;
	HBufC* iDStatus;
	TBool iDButtonOn, iDStatusError, iDButtonDown;
	TInt iDProgress;
	TRect iDButtonRect;
	TBool iDOpen, iDRemove;     // the Open button / the bin are shown
	TRect iDOpenRect, iDRemoveRect;
	TInt iDExtraDown;           // 1 = Open, 2 = the bin under the finger, 0 = none
	CFbsBitmap* iPageIcon;      // the open page's icon at its size there
	CFbsBitmap* iPageMask;
	TInt iPageIconState;        // TPheRow::TIcon
	RPointerArray<TPheShot> iShots;
	TInt iShotGeneration, iFullGeneration;
	TRect iShotRect;            // where the strip is on the screen (empty: no strip)
	TInt iShotW;                // the strip's whole width
	TInt iShotX;                // how far it is moved
	TReal iShotXF, iShotVel;
	TInt iShotDownX;
	TBool iShotDrag;            // the finger moves the strip, not the page
	TInt iShotPress, iShotSel;  // the picture under the finger / chosen by keys, or -1
	TInt iShotOpen;             // the picture over the whole view, or -1
	TBool iShotDown;
	CFbsBitmap* iFullShot;
	TInt iFullState;
	TRect iRetryRect;
	TBool iRetryDown;
	};

#endif
