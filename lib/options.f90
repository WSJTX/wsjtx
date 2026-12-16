module options
  !
  ! Source code copied from:
  ! http://fortranwiki.org/fortran/show/Command-line+arguments
  !
  implicit none

  type option
     !> Long name.
     character(len=100) :: name
     !> Does the option require an argument?
     logical :: has_arg
     !> Corresponding short name.
     character :: chr
     !> Description.
     character(len=500) :: descr
     !> Argument name, if required.
     character(len=20) :: argname
   contains
     procedure :: print => print_opt
  end type option

  type getopt_cursor
     integer :: pos = 1
  end type getopt_cursor

contains

  !> Parse command line options from an explicit argument array.
  subroutine getopt_argv (args, arg_lengths, nargs, cursor, options, longopts, &
       optchar, optarg, arglen, stat, offset, remain, err, err_msg)
    use iso_fortran_env, only: error_unit

    character(len=*), intent(in) :: args(:)
    integer, intent(in) :: arg_lengths(:)
    integer, intent(in) :: nargs
    type(getopt_cursor), intent(inout) :: cursor
    character(len=*), intent(in), optional :: options
    type(option), intent(in), optional :: longopts(:)
    character, intent(out), optional :: optchar
    character(len=*), intent(out), optional :: optarg
    integer, intent(out), optional :: arglen
    integer, intent(out), optional :: stat
    integer, intent(out), optional :: offset
    integer, intent(out), optional :: remain
    logical, intent(in), optional :: err
    character(len=*), intent(out), optional :: err_msg

    character(len=500) :: arg, message
    integer :: chrpos, length, st, id, pos
    character :: chr
    character(len=100) :: longopt_name
    logical :: long

    pos = cursor%pos
    id = 0
    chr = ' '
    arg = ' '
    length = 0
    long = .false.
    longopt_name = ' '
    message = ' '

    ! no more arguments left
    if (pos > nargs) then
       pos = pos - 1
       st = 1
       goto 10
    end if

    arg = args(pos)
    length = arg_lengths(pos)

    ! is argument an option?
    if (arg(1:1) == '-') then

       chr = arg(2:2)

       ! too long ('-xxxx...') for one dash?
       if (chr /= '-' .and. len_trim(arg) > 2) then
          st = -1
          goto 10
       end if

       ! forced stop ('--')
       if (chr == '-' .and. arg(3:3) == ' ') then
          st = 1
          goto 10
       end if

       ! long option ('--xxx...')
       if (chr == '-') then

          long = .true.

          ! check if valid
          id = lookup(arg(3:))

          ! option is invalid, stop
          if (id == 0) then
             st = -1
             goto 10
          end if

          chr = longopts(id)%chr
          longopt_name = longopts(id)%name

          ! check if option requires an argument
          if (.not. longopts(id)%has_arg) then
             st = 0
             goto 10
          end if

          ! check if there are still arguments left
          if (pos == nargs) then
             st = -2
             goto 10
          end if

          ! go to next position
          pos = pos + 1

          ! get argument
          arg = args(pos)
          length = arg_lengths(pos)

          ! make sure it is not an option
          if (arg(1:1) == '-') then
             st = -2
             pos = pos - 1
             goto 10
          end if

          st = 0
          goto 10
       end if

       ! short option
       ! check if valid
       if (present(options)) then
          chrpos = scan(options, chr)
       else
          chrpos = 0
       end if

       ! option is invalid, stop
       if (chrpos == 0) then
          st = -1
          goto 10
       end if

       ! look for argument requirement
       if (chrpos < len_trim(options)) then
          if (options(chrpos+1:chrpos+1) == ':') then

             ! check if there are still arguments left
             if (pos == nargs) then
                st = -2
                goto 10
             end if

             ! go to next position
             pos = pos + 1

             ! get argument
             arg = args(pos)
             length = arg_lengths(pos)

             ! make sure it is not an option
             if (arg(1:1) == '-') then
                st = -2
                pos = pos - 1
                goto 10
             end if

          end if
       end if

       ! if we get to this point, no error happened
       ! return option and the argument (if there is one)
       st = 0
       goto 10
    end if

    ! not an option, parsing stops
    st = 1
    ! we are already at the first non-option argument
    ! go one step back to the last option or option argument
    pos = pos - 1


    ! error handling and setting of return values
10  continue

    select case (st)
    case (-1)
       message = "error: unrecognised option: " // trim(arg)
    case (-2)
       if (.not. long) then
          message = "error: option -" // chr // " requires an argument"
       else
          message = "error: option --" // trim(longopt_name) // " requires an argument"
       end if
    end select

    if (present(err_msg)) err_msg = message

    if (present(err)) then
       if (err .and. st < 0) then
          write (error_unit, *) trim(message)
       end if
    end if

    if (present(optchar)) optchar = chr
    if (present(optarg))  optarg  = arg
    if (present(arglen))  arglen  = length
    if (present(stat))    stat    = st
    if (present(offset))  offset  = pos
    if (present(remain))  remain  = nargs - pos

    ! setup pos for next call to getopt_argv
    cursor%pos = pos + 1

  contains

    integer function lookup (name)
      character(len=*), intent(in) :: name
      integer :: i

      ! if there are no long options, skip the loop
      if (.not. present(longopts)) goto 10

      do i = 1, size(longopts)
         if (name == longopts(i)%name) then
            lookup = i
            return
         end if
      end do
      ! if we get to this point, the option was not found

10    lookup = 0
    end function lookup

  end subroutine getopt_argv

  !> Parse command line options. Options and their arguments must come before
  !> all non-option arguments. Short options have the form "-X", long options
  !> have the form "--XXXX..." where "X" is any character. Parsing can be
  !> stopped with the option '--'.
  subroutine getopt (options, longopts, optchar, optarg, arglen, stat, &
       offset, remain, err)

    character(len=*), intent(in), optional :: options
    type(option), intent(in), optional :: longopts(:)
    character, intent(out), optional :: optchar
    character(len=*), intent(out), optional :: optarg
    integer, intent(out), optional :: arglen
    integer, intent(out), optional :: stat
    integer, intent(out), optional :: offset
    integer, intent(out), optional :: remain
    logical, intent(in), optional :: err

    type(getopt_cursor), save :: cursor = getopt_cursor(1)
    logical, save :: initialized = .false.
    integer, save :: cnt = 0
    character(len=500), allocatable, save :: argv(:)
    integer, allocatable, save :: argv_len(:)
    integer :: i

    if (.not. initialized) then
       cnt = command_argument_count()
       allocate(argv(max(1, cnt)), argv_len(max(1, cnt)))
       argv = ' '
       argv_len = 0
       do i = 1, cnt
          call get_command_argument (i, argv(i), argv_len(i))
       end do
       initialized = .true.
    end if

    call getopt_argv (argv, argv_len, cnt, cursor, options, longopts, &
         optchar, optarg, arglen, stat, offset, remain, err)

  end subroutine getopt

  !============================================================================

  !> Print an option in the style of a man page.
  subroutine print_opt (opt, unit)
    class(option), intent(in) :: opt
    integer, intent(in) :: unit

    integer :: l, c1, c2

    if (opt%has_arg) then
       write (unit, '(1x,"-",a,1x,a)') opt%chr, trim(opt%argname)
       write (unit, '(1x,"--",a,1x,a)') trim(opt%name), trim(opt%argname)
    else
       write (unit, '(1x,"-",a)') opt%chr
       write (unit, '(1x,"--",a)') trim(opt%name)
    end if
    l = len_trim(opt%descr)

    ! c1 is the first character of the line
    ! c2 is one past the last character of the line
    c1 = 1
    do
       if (c1 > l) exit
       ! print at maximum 4+76 = 80 characters
       c2 = min(c1 + 76, 500)
       ! if not at the end of the whole string
       if (c2 /= 500) then
          ! find the end of a word
          do
             if (opt%descr(c2:c2) == ' ') exit
             c2 = c2-1
          end do
       end if
       write (unit, '(4x,a)') opt%descr(c1:c2-1)
       c1 = c2+1
    end do

  end subroutine print_opt

end module options
