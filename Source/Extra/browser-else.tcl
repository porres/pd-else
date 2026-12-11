# generate menu tree for native objects for the canvas right click popup

# code by Porres and Seb Shader

package require pd_menus

namespace eval category_else_menu {
}

proc menu_send_else_obj {w x y item} {
    if {$item eq "else"} {  
        pdsend "$w obj $x $y $item"
    } else {
        pdsend "$w obj $x $y else/$item"
        set abslist {adsr.m~ lfo.m~ seq.m~ vca.m~ vca2.m~ vcf.m~ vco.m~ chorus.m~ delay.m~ drive.m~ flanger.m~ phaser.m~ crush.m~ plate.rev.m~ rm.m~ superosc.m~ gendyn.m~ plaits.m~ pluck.m~ pm6.m~ sfont.m~ presets.m sig.m~ level.m~ brane.m~ abs.pd~ allpass.filt~ float2imp~ batch.rec~ batch.write~ bin.shift~ bl.osc~ shark~ bl.wavetable~ hz2bpm bpm2hz superosc~ blip~ brickwall~ chorus~ compress~ crush~ dir damp.osc~ dispatch drunkard~ duck~ echo.rev~ envelope~ expand~ flanger~ float2sig~ free.rev~ freeze~ filter gain~ gain2~ level~ gatenorm gatenorm~ gatehold gatehold~ gaterelease gatedelay gaterelease~ grain.live~ grain.sampler~ grain.synth~ gran.player~ gran.player.mc~ graph~ hann~ hip.bw~ lop.bw~ mag~ maxpeak~ meter~ meter2~ meter4~ meter8~ metronome~ mix2~ mix4~ mono.rev~ morph~ ms2samps~ noisegate~ norm~ oscbank~ oscnoise~ out.mc~ out~ out4~ out8~ perlin~ phaser~ keytrack keytrack~ keytrack2 keytrack2~ ping.pong~ ping.pong.mc~ pitch.shift~ plate.rev~ play.file~ player~ player.mc~ polymetro~ pvoc.freeze~ pvoc.live~ pvoc.player~ pvoc.player.mc~ rec.file~ bpbank~ bp2bank~ resonbank~ resonbank2~ revdelay~ rm~ sample~ samps2ms~ setdsp~ spectrograph~ stereo.rev~ gran.live~ synth~ tremolo~ trig2bang~ vibrato~ vocoder~ voices~ above add amean any2symbol autotune autotune2 avg bangdiv biplot bpm brown car2pol cents2frac cents2scale chrono clock coeff2pz combine count db2lin dec2frac dec2hex deg2rad delete drunkard e eqdiv equal arpeggiator euclid frac.add frac.mul frac2cents frac2dec freq2midi glide glide2 smooth smooth2 gmean group hex2dec histogram impulse insert interpolate iterate keymap keypress lastvalue lcm lfnoise lfo lin2db rand.dev list.harm list.inc list.seq mag makenote2 markov median meter midi.clock midi.in midi.learn midi.out midi2freq mono mono~ morph mov.avg ms2samps nmess dur2beat beat2ms ms2beat note2midi op osc.receive osc.send pattern phasor pi pick pimp midi2note pol2car polymetro presets pulse pz2coeff rad2deg rampnoise rand.dist rand.list randpulse randpulse2 range rec2 remove replace retune reverse rotate samps2ms scala scale2cents scale2freq scales schmitt score score2 scramble sendmidi sequencer slew slew2 speed stack status stepnoise store stream sum swap2 sysrt.in sysrt.out tabgen tap tempo timed.gate trig2bang unite vca~ vca2~ ms.enc~ ms.dec~ formfm~ packet~ gatemin~ gatemin filter intervals sortnote notes.on reorder lsystem}
        foreach abstraction $abslist {
            if {$item eq $abstraction} {  
                pdsend "pd-$item.pd loadbang"
                break
            }
        }
    } 
}

# set nested lists
proc category_else_menu::load_else_menutree {} {
    set menutree { 
        {assorted
            {else}}
        {gui
            {control
                {knob drum.seq bicoeff pad messbox mtx.ctl biplot zbiplot pic colors function circle slider2d display incdec button popmenu keyboard range.hsl range.vsl multi.hsl multi.vsl note openfile}}
            {signal
                {numbox~ out.mc~ out~ out4~ out8~ gain~ gain2~ level~ graph~ spectrograph~ meter~ meter2~ meter4~ meter8~ scope~ scope3d~  mix2~ mix4~ setdsp~}}
        }
        {time
            {chrono datetime}}
        {table
            {buffer tabgen tabreader tabreader~ tabreader.mc~}}
        {tuning/notes
            {intervals notes.on sortnote hz2bpm bpm2hz scales scale2freq scala autotune autotune2 makenote2 retune eqdiv cents2scale scale2cents cents2frac frac2cents dec2frac frac2dec freq2midi midi2freq note2midi midi2note dur2beat beat2ms ms2beat}}
        {patch/subpatch\ management
            {loadbanger closebang args meter presets dollsym sender receiver retrieve dispatch var send2~ blocksize~ nop~ click properties fonts fontsize canvas.active canvas.bounds canvas.gop canvas.pos canvas.edit canvas.vis canvas.name canvas.setname canvas.zoom sendmidi abs.pd~}}
        {message\ management
            {format swap2 nmess unite separate symbol2any any2symbol filter changed hot initmess message default pack2 pick limit spread router route2 routeall routetype selector stack store morph interpolate sig2float~ float2sig~ pipe2 robin shift messcoll}}
        {list\ management
            {break order combine delete remove equal reorder listspread group iterate insert scramble sort reverse rotate replace sum slice stream merge unmerge unique amean gmean list.inc rand.dev list.harm lace delace}}
        {file\ management
            {dir}}
        {nested\ lists
            {nlist.define nlist.insert nlist.delete nlist.append nlist.prepend nlist.depth nlist.flat nlist.get nlist.iter nlist.len nlist.set nlist.sweep nlist.dive nlist.walk}}
        {dictionary
            {dict.define dict.add dict.delete dict.get dict.has dict.keys dict.set dict.size}}
        {midi
            {midi midi.learn midi.in midi.out sysrt.in sysrt.out ctl.in ctl.out touch.in touch.out ptouch.in ptouch.out pgm.in pgm.out bend.in bend.out note.in note.out midi.clock noteinfo panic mono mono~ voices voices~ suspedal keytrack keytrack~ keytrack2 keytrack2~}}
        {osc/network
            {osc.route osc.format osc.parse osc.send osc.receive pdlink pdlink~}}
        {data/signal\ math
            {functions
                {add add~ median avg tanh atan2~ sign sign~ mov.avg count gcd lcm frac.add frac.mul ceil ceil~ factor floor floor~ trunc trunc~ rint rint~ quantizer quantizer~ fold fold~ lastvalue mag mag~ sin~ tanh~ wrap2 wrap2~ op op~}}
            {conversion
                {hex2dec dec2hex bpm car2pol car2pol~ cents2ratio cents2ratio~ ms2samps ms2samps~ db2lin db2lin~ dbgain~ float2bits hz2rad lin2db lin2db~ deg2rad rad2deg pz2coeff coeff2pz rad2hz ratio2cents ratio2cents~ samps2ms samps2ms~ pol2car pol2car~ rescale rescale~}}
            {constant\ values
                {sr~ nyquist~ pi e}}
        }
        {logic
            {loop}}
        {audio\ multichannel\ tools
            {nchs~ mix~ group~ repeat~ select~ pick~ get~ sum~ merge~ unmerge~ slice~ lace~ delace~}}       
        {analog\ circuitry\ emulation
            {circuit~}}    
        {scripting
            {lua}}
        {sampling\ playing\ granulation
            {player~ player.mc~ gran.player~ gran.player.mc~ gran.live~ pvoc.player~ pvoc.player.mc~ pvoc.live~ batch.rec~ bach.write~ rec.file~ play.file~ tabplayer~ tabwriter~ sfload sfinfo sample~ streamin~ streamout~}}
        {dsp
            {fade\ pan\ routing
                {fader~ autofade~ autofade.mc~ autofade2~ autofade2.mc~ balance~ ms.enc~ ms.dec~ width~ pan2~ pan4~ pan.stereo~ pan~ pan.mc~ spread~ spread.mc~ rotate~ rotate.mc~ xfade~ xfade.mc~ xgate~ xgate.mc~ xgate2~ xgate2.mc~ xselect~ xselect.mc~ xselect2~ xselect2.mc~ mtx~ mtx.mc~}}
            {fx
                {assorted
                    {vca~ vca2~ downsample~ conv~ chorus~ shaper~ crusher~ drive~ power~ flanger~ freq.shift~ pitch.shift~ ping.pong~ ping.pong.mc~ rm~ tremolo~ vibrato~ vocoder~ morph~ freeze~ pvoc.freeze~ phaser~}}
                {delay
                    {del.in~ del.out~ fbdelay~ fbdelay2~ ffdelay~ revdelay~ filterdelay~}}
                {dynamics
                    {compress~ limit~ sidechain~ expand~ noisegate~ norm~}}
                {reverberation
                    {allpass.rev~ comb.rev~ echo.rev~ mono.rev~ stereo.rev~ free.rev~ giga.rev~ plate.rev~ fdn.rev~}}
                {filters
                    {allpass.2nd~ allpass.filt~ bitnormal~ comb.filt~ lop.bw~ hip.bw~ biquads~ bandpass~ bp2~ bandstop~ crossover~ bicoeff2 brickwall~ eq~ highpass~ highshelf~ lop2~ lop3~ hip2~ lowpass~ moog~ lowshelf~ mov.avg~ bpbank~ bp2bank~ resonbank~ resonbank2~ resonant~ resonator~ resonator2~ svfilter~ svfilter2~ conv.filt~}}     
            }
            {fft
                {pvretune~ hann~ bin.shift~}}
        }
        {synthesis
            {oscillators
                {cosine~ impulse~ impulse2~ parabolic~ pulse~ saw~ saw2~ oscbank~ superosc~ oscnoise~ sine~ square~ tri~ gaussian~ vsaw~ fm~ pm~ wavetable~ wt2d~ shark~ blip~ bl.osc~ bl.imp~ bl.imp2~ bl.saw~ bl.saw2~ bl.square~ bl.tri~ bl.vsaw~ bl.wavetable~ damp.osc~}}
            {chaotic\ stochastic\ noise
                {white~ brown~ perlin~ velvet~ crackle~ cusp~ fbsine~ fbsine2~ gbman~ gray~ henon~ ikeda~ latoocarfian~ lorenz~ lfnoise~ lincong~ logistic~ quad~ stepnoise~ rampnoise~ randpulse~ randpulse2~ standard~ pink~ xmod~ xmod2~ gendyn~}}
            {synthesizers
                {pm2~ pm4~ pm6~ sfont~ sfz~ plaits~ synth~}}
            {granular
                {grain.synth~ grain.live~ grain.sampler~}}
            {formant/vowel
                {formlet~ formant~ paf~ vosim~ formfm~ packet~}}
            {physical\ modeling
                {pluck~ dummy}}
            {drum
                {bassdrum~ dummy}}
        }
        {data/signal\ control
            {sequencers
                {arpeggiator euclid score score2 pattern list.seq sequencer sequencer~ phaseseq~ impseq~ rec rec2}}
            {envelopes
                {decay~ asr~ adsr~ envgen~ envelope~}}
            {mouse\ keyboard
                {mouse canvas.mouse keycode keymap keypress}}
            {ramp\ line/curve\ generators
                {ramp~ susloop~ function~ slew slew~ slew2 slew2~ lag~ lag2~ glide glide~ glide2 glide2~ smooth~ smooth smooth2~ smooth2}}
            {random/stochastic/fractal
                {lsystem rand.f rand.f~ rand.i rand.i~ rand.list rand.u rand.dist rand.hist histogram markov drunkard drunkard~ brown randpulse randpulse2 lfnoise stepnoise rampnoise}}
            {control\ rate\ lfo
                {lfo phasor pimp impulse pulse}}
            {triggers
                {above above~ bangdiv chance chance~ dust~ dust2~ gatenorm gatenorm~ gatehold gatehold~ gaterelease gaterelease~ gatemin~ gatemin gatedelay~ gatedelay gate2imp~ pimp~ pimpmul~ pulsecount~ pulsediv~ sh~ schmitt schmitt~ status status~ trig.delay~ toggleff~ timed.gate timed.gate~ match~ trig2bang trig2bang~ trighold~}}
            {triggers\ clock
                {clock metronome metronome~ polymetro polymetro~ speed tempo tempo~}}
        }
        {analysis
            {changed~ changed2~ detect~ lastvalue~ median~ elapsed tap range range~ maxpeak~ follow~ peak~ rms~ mov.rms~ vu~ zerocross~ beat~}}
    }
    return $menutree
}

proc category_else_menu::load_merda_menutree {} {
    set menutree { 
        {classic
            {adsr.m~ lfo.m~ seq.m~ vca.m~ vca2.m~ vcf.m~ vco.m~}}
        {fx
            {chorus.m~ delay.m~ drive.m~ flanger.m~ phaser.m~ crush.m~ plate.rev.m~ rm.m~}}
        {generators
            {superosc.m~ gendyn.m~ plaits.m~ pluck.m~ pm6.m~ sfont.m~}}
        {tools
            {presets.m sig.m~ level.m~}}
        {extra
            {brane.m~}}
    }
    return $menutree
}

proc category_else_menu::build_menu {parent_menu node x y} {
    set name [lindex $node 0]

    # Create menu for this node
    set current_menu $parent_menu.$name
    menu $current_menu
    $parent_menu add cascade -label $name -menu $current_menu
    
    # Process each remaining element directly (these are submenus or item lists)
    set remaining [lrange $node 1 end]
    
    set count 0
    foreach element $remaining {
        # Debug: check if second element exists and is a list
        set second [lindex $element 1]
        # Determine if this element is a submenu or item list
        # A submenu has: first part is a name (string), remaining parts are lists
        set is_submenu 0
        if {[llength $element] >= 2} {
            set is_submenu 1
            for {set j 1} {$j < [llength $element]} {incr j} {
                if {[llength [lindex $element $j]] <= 1} {
                    set is_submenu 0
                    break
                }
            }
        }
        if {$is_submenu} {
            build_menu $current_menu $element $x $y
        } elseif {[llength $element] > 1} {
            # Element is a list of items - add each as command, skip dummy
            foreach item $element {
                if {$item eq "dummy"} continue
                $current_menu add command \
                    -label [regsub -all {^\-$} $item {−}] \
                    -command "menu_send_else_obj \$::focused_window $x $y {$item}"
            }
        } else {
            # Element is a single item
            $current_menu add command \
                -label [regsub -all {^\-$} $element {−}] \
                -command "menu_send_else_obj \$::focused_window $x $y {$element}"
        }
        incr count
    }
}

proc category_else_menu::create {cmdstring code result op} {
    if {!$::category_else_menu::enabled} { return }
    set mymenu [lindex $cmdstring 1]
    set x [lindex $cmdstring 3]
    set y [lindex $cmdstring 4]
    # else
    set menutree [load_else_menutree]
    $mymenu add separator
    # Create the main else menu
    set category "else"
    menu $mymenu.$category
    $mymenu add cascade -label $category -menu $mymenu.$category
    # Process each top-level item
    foreach item $menutree {
        build_menu $mymenu.$category $item $x $y
    }
    #merda
    set menutree [load_merda_menutree]
    set category "merda"
    menu $mymenu.$category
    $mymenu add cascade -label $category -menu $mymenu.$category
    # Process each top-level item
    foreach item $menutree {
        build_menu $mymenu.$category $item $x $y
    }
}

proc category_else_menu::read_browser_cfg {} {
    set ::category_else_menu::enabled [::pd_guiprefs::read else_browser_enabled]
    if {$::category_else_menu::enabled eq ""} {
        set ::category_else_menu::enabled 1 
    }
    if {$::category_else_menu::enabled == 1} {
        ::pdwindow::post "ELSE browser plugin is Enabled\n\n"
    } else {
        ::pdwindow::post "ELSE browser plugin is Disabled\n\n"
    }
}

proc category_else_menu::write_config {{filename browser.cfg}} {
    ::pd_guiprefs::write else_browser_enabled $::category_else_menu::enabled
}

trace add execution ::pdtk_canvas::create_popup leave category_else_menu::create

proc category_else_menu::add_menu_entry {} {
    .preferences add separator
    .preferences add checkbutton \
        -label [_ "Enable ELSE Browser"] \
        -variable ::category_else_menu::enabled \
        -command {category_else_menu::write_config}
}

category_else_menu::read_browser_cfg
category_else_menu::add_menu_entry
