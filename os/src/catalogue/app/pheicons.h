// Copyright The Phorepoc Authors
// SPDX-License-Identifier: AGPL-3.0-only

// pheicons.h -- OURS: Catalogue's lazy icon loader. One icon at a time, never while the list is moving: the nearest
// visible row that has no icon yet is fetched into the persistent cache (c:\private\e70157fa\icons\<hash>.png), decoded
// asynchronously and scaled to the row's icon size. The next start finds every icon in the cache and needs no network.
#ifndef PHEICONS_H
#define PHEICONS_H

#include <e32base.h>
#include <f32file.h>
#include <imageconversion.h>
#include "pheworker.h"

class CPheCatalogueView;

class CPheIconLoader : public CActive, public MPheJobObserver
	{
public:
	static CPheIconLoader* NewL(CPheCatalogueView& aView);
	~CPheIconLoader();
	void Kick();                                    // something may be loadable now
	void NetworkChanged() { iNetDown = EFalse; }    // (a refresh got through: icons may be fetched again)

private:
	CPheIconLoader(CPheCatalogueView& aView);
	void JobDone(TInt aId, TInt aResult);              // MPheJobObserver: the icon download thread ended
	void ConstructL();
	void RunL();
	void DoCancel();
	void Schedule(TInt aMs);
	void StartDecodeL(const TDesC& aPath);
	void Decode(const TDesC& aPath);
	void RenderSvgL(const TDesC& aPath);           // an SVG icon: rendered at the row's size (synchronous, small)
	void FinishDecodeL();
	void Drop();
	static void CachePath(const TDesC8& aUrl, TDes& aPath, TBool aShot);
	void FinishShotL();                            // a picture of an app's page: scaled smoothly to the size the view asks

	enum TState { EIdle, EWait, EBusy, EFetch, EDecode };
	CPheCatalogueView& iView;
	CPheJob* iJob;
	TFileName iPath;
	RFs iFs;
	RTimer iTimer;
	TState iState;
	CImageDecoder* iDecoder;
	CFbsBitmap* iSrc;
	CFbsBitmap* iSrcMask;
	TInt iRow;
	TInt iGeneration;
	TBool iNetDown;
	TInt iTries;                // fetch attempts for the row being loaded
	TInt iDone;
	// the decoded, scaled icons of this run by URL hash: a page change rebuilds its rows, and their icons come back at
	// once (a duplicate handle of the same bitmap) instead of a PNG decode each, one after another
	struct TCached { TUint32 iHash; CFbsBitmap* iIcon; CFbsBitmap* iMask; };
	RArray<TCached> iCache;
	static TUint32 Hash(const TDesC8& aUrl);
	TBool FromCache(TInt aRow);
	void Remember(const TDesC8& aUrl, const CFbsBitmap* aIcon, const CFbsBitmap* aMask);
	};

#endif
