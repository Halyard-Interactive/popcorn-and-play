"""YouTube sign-in for the 3DS: start, check, sign out. (The dashboard has its own copies in admin.py.)"""

from __future__ import annotations

from fastapi import APIRouter, Depends, HTTPException

from ..account import AccountError, account
from ..pairing import require_device

router = APIRouter(dependencies=[Depends(require_device)])


@router.get("/account")
async def status() -> dict:
    await account.ensure_profile()
    return account.status()


@router.post("/account/signin")
async def signin() -> dict:
    try:
        return await account.start()
    except AccountError as e:
        raise HTTPException(status_code=502, detail=str(e)) from e


@router.post("/account/signout")
async def signout() -> dict:
    account.sign_out()
    return account.status()
