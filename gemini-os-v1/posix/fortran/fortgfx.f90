! fortgfx.f90 -- Fortran kernels linked into FORTGFX.ELF.
! Called by fortgfx.c which owns the window and gemkit calls.

! Packed 0xRRGGBB color from 0-255 channels.
integer function ft_color(r, g, b)
  integer, intent(in) :: r, g, b
  ft_color = iand(r,255)*65536 + iand(g,255)*256 + iand(b,255)
end function ft_color

! Linear blend of two packed colors: t in 0..256 (256 = all c2).
! (Channels are blended then repacked inline -- external procedures have
! no implicit interface here, so calling ft_color would type-check as
! REAL.)
integer function ft_mix(c1, c2, t)
  integer, intent(in) :: c1, c2, t
  integer :: r1,g1,b1,r2,g2,b2, mr, mg, mb
  r1 = ishft(c1,-16); g1 = iand(ishft(c1,-8),255); b1 = iand(c1,255)
  r2 = ishft(c2,-16); g2 = iand(ishft(c2,-8),255); b2 = iand(c2,255)
  mr = iand(r1 + (r2-r1)*t/256, 255)
  mg = iand(g1 + (g2-g1)*t/256, 255)
  mb = iand(b1 + (b2-b1)*t/256, 255)
  ft_mix = mr*65536 + mg*256 + mb
end function ft_mix

! Deterministic per-pixel shade for the plasma-ish backdrop:
! folds x,y into a 0..255 intensity via xor-shift mixing (all integer).
integer function ft_shade(x, y)
  integer, intent(in) :: x, y
  integer :: v
  v = ieor(x*73 + y*149, y*31 - x*17)
  v = ieor(v, ishft(v, 7))
  v = iand(v, 255)
  ft_shade = v
end function ft_shade
