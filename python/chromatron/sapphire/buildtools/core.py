#
# <license>
# 
#     This file is part of the Sapphire Operating System.
# 
#     Copyright (C) 2013-2021  Jeremy Billheimer
# 
# 
#     This program is free software: you can redistribute it and/or modify
#     it under the terms of the GNU General Public License as published by
#     the Free Software Foundation, either version 3 of the License, or
#     (at your option) any later version.
# 
#     This program is distributed in the hope that it will be useful,
#     but WITHOUT ANY WARRANTY; without even the implied warranty of
#     MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
#     GNU General Public License for more details.
# 
#     You should have received a copy of the GNU General Public License
#     along with this program.  If not, see <http://www.gnu.org/licenses/>.
# 
# </license>
#

import os
import sys
import shutil
import logging
import json
import multiprocessing
import subprocess
import shlex
import uuid
import crcmod
import struct
import argparse
import hashlib
import urllib.request, urllib.parse, urllib.error
import tarfile
import zipfile
from datetime import datetime
import configparser
from pprint import pprint
from . import firmware_package
from .firmware_package import FirmwarePackage, get_build_package_dir, get_firmware_package, FirmwarePackageNotFound
from . import esptool
from io import StringIO

from . import settings
from . import serial_monitor

from intelhex import IntelHex

from sapphire.devices.sapphiredata import KVMetaField, KVMetaFieldWidePtr
from sapphire.common import util, catbus_string_hash
from fnvhash import fnv1a_32


# old upgrade FW:
CHROMATRON_ESP_UPGRADE_FWID = '4b2e4ce5-1f41-494e-8edd-d748c7c81dcb'.replace('-', '')

CHROMATRON_ESP_UPGRADE_1MB_FWID = '943dc7f1-e040-4fee-8b63-7c902e0082f8'.replace('-', '')
CHROMATRON_ESP_UPGRADE_4MB_FWID = '07d3a99e-8546-4447-8463-c9d90077cc40'.replace('-', '')

ESP_UPGRADE_FW = [CHROMATRON_ESP_UPGRADE_1MB_FWID, CHROMATRON_ESP_UPGRADE_4MB_FWID]


class SettingsParseException(Exception):
    pass

class ProjectNotFoundException(Exception):
    pass

class AmbiguousProjectName(ProjectNotFoundException):
    pass

class AppZipNotFound(Exception):
    pass

class BuildFailedException(Exception):
    pass


# toolchain that builds a host binary with the system compiler: no flash image,
# no firmware package
SIM_TOOLCHAIN = 'SIM'

DEPFILE_TOOLCHAINS_EXCLUDED = ('XTENSA', 'ESP32', 'ESP32S3', 'ESP32_bootloader', 'ESP32S3_bootloader')


def uses_dep_files(settings):
    # the xtensa toolchains drive the preprocessor differently: dep files are
    # passed on the compiler command line by the esp settings instead
    return settings["TOOLCHAIN"] not in DEPFILE_TOOLCHAINS_EXCLUDED


def uses_flash_image(settings):
    # objcopy/ihex, the firmware info structure, the kv meta index and the
    # firmware package all describe a flash image: a host binary has none
    return settings["TOOLCHAIN"] != SIM_TOOLCHAIN


def binutil(settings, tool):
    # Path to a binutils tool, quoted for runcmd(). An empty BINTOOLS means the
    # tool is resolved from PATH, which is the case for the host toolchain.
    # The quoting has to wrap the whole path: quoting the directory and then
    # joining to it produces '""/tool', which shlex reads as '/tool'.
    path = os.path.join(settings["BINTOOLS"], tool) if settings["BINTOOLS"] else tool

    return '"' + path + '"'


KV_PREFIX = '__KV__'
lowercase = list('abcdefghijklmnopqrstuvwxyz')
uppercase = list('ABCDEFGHIJKLMNOPQRSTUVWXYZ')
digits = list('1234567890')
KV_CHARS = lowercase
KV_CHARS.extend(uppercase)
KV_CHARS.extend(['_'])
KV_CHARS.extend(digits)
    
SETTINGS_DIR                = os.path.dirname(os.path.abspath(settings.__file__))
SETTINGS_FILE               = 'settings.json'
DATA_DIR                    = firmware_package.data_dir()
MASTER_HASH_DB_FILE         = os.path.join(DATA_DIR, 'kv_hashes.json')
# toolchains are vendored in the repo's toolchains/ dir; builds run from the repo root.
# The .tar.xz archives are checked in alongside the trees they extract to.
TOOLS_DIR                   = os.path.join(os.getcwd(), 'toolchains')
LIB_INIT_FILENAME           = '__libs.c'
FX_COMPILER_COMMAND         = 'chromatron compile'
FX4_COMPILER_COMMAND        = 'fx4'
PROJECT_NAME_PLACEHOLDER    = '%(PROJ_NAME)'

# directories that never hold a project manifest: build output, dependencies,
# vendored tool trees and tool caches
DISCOVERY_SKIP_DIRS         = ('build', 'obj', 'dep', 'dist', 'bin', 'htmlcov', 'node_modules')
DISCOVERY_SKIP_PREFIXES     = ('esp-idf',)

class WorkspacePaths(object):
    # Path layout of a workspace: the top level folder of a project tree, which
    # holds targets/, configurations/ and the build scripts.
    #
    # The root is resolved once, at the start of a build run, and carried with
    # the builder that owns it. It is never derived from the process working
    # directory at the point of use: builders chdir into project directories
    # while they work (see Builder.compile()).
    def __init__(self, root=None):
        self.root = os.path.abspath(root or os.getcwd())

        self.base_dir           = self.root
        self.targets_dir        = os.path.join(self.root, 'targets')
        self.boards_file        = os.path.join(self.targets_dir, 'boards.json')
        self.build_configs_dir  = os.path.join(self.root, 'configurations')
        self.build_configs_fwid_file = os.path.join(self.build_configs_dir, 'fwid.json')


tools_linux = [
    ('http://downloads.arduino.cc/tools/', 'avrdude-6.0.1-arduino5-x86_64-pc-linux-gnu.tar.bz2'),
    ('http://downloads.arduino.cc/tools/', 'avr-gcc-4.9.2-atmel3.5.3-arduino2-x86_64-pc-linux-gnu.tar.bz2')
]

tools_darwin = [
    ('http://downloads.arduino.cc/tools/', 'avrdude-6.0.1-arduino5-i386-apple-darwin11.tar.bz2'),
    ('http://downloads.arduino.cc/tools/', 'avr-gcc-4.9.2-atmel3.5.3-arduino2-i386-apple-darwin11.tar.bz2')
]

tools_windows = [
    ('http://downloads.arduino.cc/tools/', 'avrdude-6.0.1-arduino5-i686-mingw32.zip'),
    ('http://downloads.arduino.cc/tools/', 'avr-gcc-4.9.2-atmel3.5.3-arduino2-i686-mingw32.zip')
]

build_tool_archives = {
    'linux': tools_linux,
    'linux2': tools_linux,
    'darwin': tools_darwin,
    'win32': tools_windows
}

def get_tools():
    try:
        os.makedirs(TOOLS_DIR)

    except OSError:
        pass # already exists

    cwd = os.getcwd()

    os.chdir(TOOLS_DIR)

    for tool in build_tool_archives[sys.platform]:
        urllib.request.URLopener().retrieve(tool[0] + tool[1], tool[1])

        if tool[1].endswith('.tar.bz2'):
            tar = tarfile.open(tool[1])
            tar.extractall()
            tar.close()

        elif tool[1].endswith('.zip'):
            zf = zipfile.ZipFile(tool[1])
            zf.extractall()
            zf.close()

        else:
            raise Exception("no decompressor available")

    os.chdir(cwd)

def ensure_toolchain( cc ):
    """
    Toolchains are checked in as .tar.xz archives in TOOLS_DIR and extracted
    next to them the first time a build needs one, so a fresh clone can build
    without a separate install step.

    No-op unless cc resolves inside TOOLS_DIR and the compiler is missing, so
    this costs one isfile() once a toolchain is already extracted.
    """

    if not cc:
        return False

    tools = os.path.abspath( TOOLS_DIR )
    cc = os.path.abspath( cc )

    # host compilers ("gcc" for the SIM target) and any explicit CC override in
    # a settings.json live outside TOOLS_DIR: there is nothing to extract
    if not cc.startswith( tools + os.sep ):
        return False

    name = os.path.relpath( cc, tools ).split( os.sep )[0]
    target = os.path.join( tools, name )

    if os.path.isfile( cc ):
        return False

    archive = os.path.join( tools, name + '.tar.xz' )

    if not os.path.isfile( archive ):
        # no archive for it: let the compiler check below report the problem
        return False

    logging.info( "extracting toolchain %s" % (name) )

    # stage next to the target and move into place in one step, so a concurrent
    # build never observes a half-written toolchain
    staging = os.path.join( tools, '.staging-%s-%d' % (name, os.getpid()) )

    if os.path.exists( staging ):
        shutil.rmtree( staging )

    try:

        os.makedirs( staging )

        # the archives are first party and store <name>/... at the top level
        with tarfile.open( archive, 'r:xz' ) as tar:
            tar.extractall( path=staging, filter='tar' )

        if not os.path.isdir( os.path.join( staging, name ) ):
            raise Exception( "%s does not contain a %s/ directory" % ( archive, name ) )

        if not os.path.exists( target ):
            # loses the race to a concurrent build: drop ours, theirs is fine
            os.rename( os.path.join( staging, name ), target )

        return True

    finally:

        if os.path.exists( staging ):
            shutil.rmtree( staging )

def run_command(cmd, tofile=False, tolog=True, log_status=True):
    # run a command and return (exit status, output)
    logging.debug(cmd)

    try:
        p = subprocess.Popen(shlex.split(cmd), stdout=subprocess.PIPE, stderr=subprocess.STDOUT)

    except OSError as e:
        logging.error("Error running command: %s" % (cmd))
        raise

    output = ''

    for line in p.stdout.readlines():
        output += line.decode('utf-8')

    status = p.wait()

    if status != 0 and log_status:
        logging.error("Command failed (%d): %s" % (status, cmd))

    if output != '':
        if tofile:
           f = open(tofile, 'w')
           f.write(output)
           f.close()

        elif tolog:
            logging.warning("\n" + output)

    return status, output


def runcmd(cmd, tofile=False, tolog=True):
    status, output = run_command(cmd, tofile=tofile, tolog=tolog)

    return output


def compile_file(job):
    # Worker for Builder.compile(): runs one compiler invocation and hands the
    # output back to the parent instead of logging it, so that parallel
    # diagnostics don't interleave in the log.
    source, cmd = job

    status, output = run_command(cmd, tolog=False, log_status=False)

    return source, status, output


def get_builder(target_dir, board_type, build_loader=False, fnv_hash=True, root=None, **kwargs):
    builder = Builder(target_dir, board_type, fnv_hash=fnv_hash, root=root, **kwargs)

    modes = {"os": OSBuilder,
             "loader": LoaderBuilder, 
             "arm_loader": ARMLoaderBuilder, 
             "esp8266_loader": ESP8266LoaderBuilder,
             "esp32_loader": ESP32LoaderBuilder,
             "esp32_s3_loader": ESP32LoaderBuilder,
             "app": AppBuilder, 
             "lib": LibBuilder, 
             "exe": ExeBuilder}

    if builder.settings.get("TOOLCHAIN") == SIM_TOOLCHAIN:
        # a host target has no flash image: build applications as executables
        modes = dict(modes, app=ExeBuilder)

    if builder.settings["BUILD_TYPE"] not in modes:
        raise Exception("Unknown build type: %s" % (builder.settings["BUILD_TYPE"]))


    return modes[builder.settings["BUILD_TYPE"]](target_dir, board_type, build_loader=build_loader, fnv_hash=fnv_hash, root=root)

class Builder(object):
    def __init__(self, target_dir, board_type=None, build_loader=False, fnv_hash=True, defines=[], root=None):
        self.target_dir = target_dir
        self.board_type = board_type

        # inherit the caller's workspace root: builders run inside project
        # directories, so the root cannot be recovered from the cwd here
        self.paths = root if isinstance(root, WorkspacePaths) else WorkspacePaths(root)
        self.root = self.paths.root

        # projects are resolved from the workspace itself
        self.index = get_project_index(self.paths)

        self.build_loader = build_loader

        try:
            with open(self.paths.boards_file, 'r') as f:
                boards = json.loads(f.read())

        except FileNotFoundError:
            print("No board targets found!")
            boards = {}

        try:
            self.board = boards[self.board_type]

        except KeyError:
            self.board = {}

        try:
            self.settings = self.get_settings()

        except (AttributeError, FileNotFoundError):
            self.settings = {}

        try:
            self.proj_name = str(self.settings["PROJ_NAME"]) # convert from unicode

        except KeyError:
            self.proj_name = None

        try:
            self.fwid = self.settings["FWID"]

        except KeyError:
            self.fwid = None

        if fnv_hash:
            self.settings["HASH"] = "fnv"

        else:
            self.settings["HASH"] = "kv"            

        try:
            self.libraries = self.settings["LIBRARIES"]
        except KeyError:
            self.libraries = list()

        try:
            self.includes = self.settings["INCLUDES"]
        except KeyError:
            self.includes = list()

        try:
            self.defines = self.settings["DEFINES"]
        except KeyError:
            self.defines = list()

        self.defines.extend(defines)

        # load defines from board settings
        if 'defines' in self.board:
            self.defines.extend(self.board['defines'])

        if self.build_loader:
            self.defines.append("BOOTLOADER")

        try:
            # anchor to the project dir: builders compile inside project
            # directories, and these dirs are also read from elsewhere (see
            # ExeBuilder.list_source())
            self.source_dirs = [os.path.abspath(os.path.join(self.target_dir, d))
                                for d in self.settings["EXTRA_SOURCE_DIRS"]]
        except KeyError:
            self.source_dirs = list()

        # check if recursive build
        try:
            if bool(self.settings["RECURSIVE_BUILD"]):
                for root, dirs, files in os.walk(self.target_dir):
                    self.source_dirs.append(root)

        except KeyError:
            pass

        # add target dir
        self.source_dirs.append(self.target_dir)

        # skip dirs
        try:
            self.skip_dirs = [os.path.join(self.target_dir, a) for a in self.settings["SKIP_DIRS"]]
            
        except KeyError:
            self.skip_dirs = []

    def get_tools(self):
        tools = build_tool_archives[sys.platform]

    def init_logging(self):
        try:
            os.remove(self.settings["LOG_FILENAME"])

        except:
            pass

        file_logger = logging.FileHandler(filename=self.settings["LOG_FILENAME"])
        file_logger.setLevel(logging.DEBUG)
        formatter = logging.Formatter('%(asctime)s >>> %(levelname)s %(message)s', datefmt='%m/%d/%Y %I:%M:%S %p')
        file_logger.setFormatter(formatter)
        logging.getLogger('').addHandler(file_logger)

    def get_settings(self):
        app_settings = self._get_local_settings()

        # check if app settings override target type
        if "TARGET" in app_settings:
            self.board_type = app_settings["TARGET"]

        try:
            self.settings_dir = os.path.join(self.paths.targets_dir, self.board["target"])
            target_settings = True

        except KeyError:
            self.settings_dir = self.target_dir
            target_settings = False

        settings = self._get_default_settings()

        # override defaults with app settings
        for k, v in app_settings.items():
            if k == "LIBRARIES":
                settings[k].extend(v)

            else:
                settings[k] = v

        if "LINKER_SCRIPT" not in settings:
            settings["LINKER_SCRIPT"] = "linker.x"

        if "TOOLCHAIN" not in settings:
            # a target settings file must say what toolchain it wants: the old
            # silent AVR default is what made the sim target compile with avr
            # binutils
            if target_settings:
                raise SettingsParseException("TOOLCHAIN is not set in %s" % \
                                             (os.path.join(self.settings_dir, SETTINGS_FILE)))

            # building a directory with no target: no target file to fix
            logging.warning("TOOLCHAIN is not set for %s: assuming AVR" % (self.target_dir))

            settings["TOOLCHAIN"] = "AVR"

        if settings["TOOLCHAIN"] == "AVR":
            if "CC" not in settings:
                settings["CC"] = os.path.join(TOOLS_DIR, 'avr', 'bin', 'avr-gcc')

            if "BINTOOLS" not in settings:
                settings["BINTOOLS"] = os.path.join(TOOLS_DIR, 'avr', 'bin')

        elif settings["TOOLCHAIN"] == "ARM":
            if "CC" not in settings:
                settings["CC"] = os.path.join(TOOLS_DIR, 'arm', 'bin', 'arm-none-eabi-gcc')

            if "BINTOOLS" not in settings:
                settings["BINTOOLS"] = os.path.join(TOOLS_DIR, 'arm', 'bin')

        elif settings["TOOLCHAIN"] == "XTENSA":
            if "CC" not in settings:
                settings["CC"] = os.path.join(TOOLS_DIR, 'xtensa', 'bin', 'xtensa-lx106-elf-gcc')

            if "BINTOOLS" not in settings:
                settings["BINTOOLS"] = os.path.join(TOOLS_DIR, 'xtensa', 'bin')

        elif settings["TOOLCHAIN"] == "ESP32":
            if "CC" not in settings:
                settings["CC"] = os.path.join(TOOLS_DIR, 'esp-2021r2-patch3-8.4.0', 'bin', 'xtensa-esp32-elf-gcc')

            if "BINTOOLS" not in settings:
                settings["BINTOOLS"] = os.path.join(TOOLS_DIR, 'esp-2021r2-patch3-8.4.0', 'bin')

        elif settings["TOOLCHAIN"] in ["ESP32S3", "ESP32S3_bootloader"]:
            # like the classic ESP32 bootloader: the IDF 5 second stage must be
            # built with the same toolchain as the app
            if "CC" not in settings:
                settings["CC"] = os.path.join(TOOLS_DIR, 'esp-13.2.0_20240530', 'bin', 'xtensa-esp32s3-elf-gcc')

            if "BINTOOLS" not in settings:
                settings["BINTOOLS"] = os.path.join(TOOLS_DIR, 'esp-13.2.0_20240530', 'bin')

        elif settings["TOOLCHAIN"] == "ESP32_bootloader":
            # the idf 3.3-era bootloader toolchain cannot link idf 4.4 static
            # libraries (ld: final link failed: Bad value): the bootloader is
            # built with the same toolchain as the app, like idf itself does
            if "CC" not in settings:
                settings["CC"] = os.path.join(TOOLS_DIR, 'esp-2021r2-patch3-8.4.0', 'bin', 'xtensa-esp32-elf-gcc')

            if "BINTOOLS" not in settings:
                settings["BINTOOLS"] = os.path.join(TOOLS_DIR, 'esp-2021r2-patch3-8.4.0', 'bin')

        elif settings["TOOLCHAIN"] == "SIM":
            # host toolchain: the system compiler, resolved from PATH. There is
            # nothing to install under TOOLS_DIR for it.
            if "CC" not in settings:
                settings["CC"] = "gcc"

            if "BINTOOLS" not in settings:
                settings["BINTOOLS"] = ""

        else:
            raise SettingsParseException("Unknown toolchain")

        if 'FULL_NAME' not in settings:
            try:
                settings['FULL_NAME'] = settings['PROJ_NAME']

            except KeyError:
                settings['FULL_NAME'] = 'unknown'

        # extract the archived toolchain if this is a fresh clone
        ensure_toolchain( settings["CC"] )

        # fail here rather than once per source file if the compiler isn't
        # installed: the host toolchain isn't covered by --install_build_tools
        if not shutil.which(settings["CC"]):
            raise SettingsParseException("compiler not found: %s (is it installed and on PATH?)" % (settings["CC"]))

        return settings

    def _get_default_settings(self):
        try:
            return json.loads(open(os.path.join(self.settings_dir, SETTINGS_FILE)).read())

        except ValueError:
            raise SettingsParseException

    def _get_local_settings(self):
        # load app settings file
        try:
            f = open(os.path.join(self.target_dir, SETTINGS_FILE))

        # file does not exist
        except IOError:
            return dict()

        try:
            # parse settings
            app_settings = json.loads(f.read())

        except ValueError:
            raise SettingsParseException

        return app_settings

    # wrap os.listdir so we can handle errors.
    # sometimes if we do a clean right before a build, we get directories in the source_dirs
    # list that have just been deleted.
    def listdir(self, d):
        try:
            return os.listdir(d)

        except OSError:
            return []

    def list_fx_source(self):
        fx_files = []

        for d in self.source_dirs:
            for f in self.listdir(d):
                if f.endswith('.fx') or f.endswith('.fx4'):
                    fpath = os.path.join(d, f)
                    # prevent duplicates
                    if fpath not in fx_files:
                        fx_files.append(fpath)
            
        return fx_files

    def list_source(self):
        source_files = []

        for d in self.source_dirs:
            for f in self.listdir(d):
                if f.endswith('.c') or f.endswith('.cpp') or f.endswith('.s') or f.endswith('.S'):
                    fpath = os.path.join(d, f)
                    # prevent duplicates
                    if fpath not in source_files:
                        source_files.append(fpath)
            
        return source_files

    def list_headers(self):
        source_files = []

        for d in self.source_dirs:
            for f in self.listdir(d):
                if f.endswith('.h'):
                    fpath = os.path.join(d, f)
                    # prevent duplicates
                    if fpath not in source_files:
                        source_files.append(fpath)

        return source_files

    def create_source_hash(self):
        source_files = self.list_source()
        hashed_files = {}

        for fname in source_files:
            m = hashlib.sha256()
            with open(fname, 'rb') as f:
                m.update(f.read())
            hashed_files[fname] = m.hexdigest()

        return hashed_files

    def update_source_hash_file(self, exclude=()):
        hashes = self.create_source_hash()

        # files that failed to compile are not up to date: leave them out so
        # they get retried on the next build
        for fname in exclude:
            hashes.pop(fname, None)

        hash_file = open("source_hash.json", 'w+')

        hash_file.write(json.dumps(hashes))
        hash_file.close()

    def get_source_hash_file(self):
        try:
            hash_data = open("source_hash.json", 'r').read()

        except IOError:
            return {}

        try:
            return json.loads(hash_data)

        except json.decoder.JSONDecodeError:
            return {}

    def get_buildnumber(self):
        cwd = os.getcwd()

        os.chdir(self.target_dir)

        build_number = runcmd('git rev-parse --short HEAD', tolog=False).strip()

        os.chdir(cwd)

        return build_number

    def set_buildnumber(self, value):
        pass
       
    buildnumber = property(get_buildnumber, set_buildnumber)

    def get_version(self):
        s = "%s.%s" % (str(self.settings["PROJ_VERSION"]), self.buildnumber)
        return s

    version = property(get_version)

    def scan_file_for_kv(self, filename):
        try:
            with open(filename, 'r') as f:
                data = f.read()

        except UnicodeDecodeError:
            try:
                with open(filename, 'r', encoding='latin1') as f:
                    data = f.read()

            except UnicodeDecodeError:
                print(filename)
                raise

        hashes = {}

        # search for prefix
        index = data.find(KV_PREFIX)

        while index >= 0:

            # scan to end
            terminal_index = index + len(KV_PREFIX)

            while terminal_index < len(data):
                if data[terminal_index] not in KV_CHARS:
                    break

                terminal_index += 1

            kv_string = data[index + len(KV_PREFIX):terminal_index]
            define_string = KV_PREFIX + kv_string

            hashes[define_string] = catbus_string_hash(kv_string)

            index = data.find(KV_PREFIX, index + 1)

        return hashes

    def create_kv_hashes(self):
        files = self.list_source()
        files.extend(self.list_headers())

        # process source in all included projects as well
        for include in self.includes:
            b = get_project_builder(include, target=self.board_type, root=self.paths)

            files.extend(b.list_source())
            files.extend(b.list_headers())

        for lib in self.libraries:
            b = get_project_builder(lib, target=self.board_type, root=self.paths)

            files.extend(b.list_source())
            files.extend(b.list_headers())

        hashes = {}

        for f in files:
            hashes.update(self.scan_file_for_kv(f))
        
        # update hashes in master file
        db_hashes = {}

        try:
            with open(MASTER_HASH_DB_FILE, 'r') as f:
                try:
                    db_hashes.update(json.loads(f.read()))

                except ValueError:
                    pass

        except IOError:
            pass

        db_hashes.update(hashes)

        with open(MASTER_HASH_DB_FILE, 'w+') as f:
            f.write(json.dumps(db_hashes, indent=4, separators=(',', ': '))) 


        return hashes

    def clean(self):
        logging.info('Cleaning %s' % (self.target_dir))

        try:
            os.remove(os.path.join(self.target_dir, 'source_hash.json'))

        except OSError:
            pass

        for d in self.source_dirs:
            try:
                os.remove(os.path.join(d, LIB_INIT_FILENAME))

            except OSError:
                pass

        try:
            os.remove(os.path.join(self.target_dir, firmware_package.MANIFEST_FILENAME))

        except OSError:
            pass

        for f in os.listdir(self.target_dir):
            for filetype in self.settings["CLEAN_FILES"]:
                if f.lower().endswith(filetype):
                    try:
                        os.remove(os.path.join(self.target_dir, f))

                        logging.info('> Removing %s' % (f))

                    except:
                        raise

            if f in self.settings["CLEAN_DIRS"]:
                try:
                    shutil.rmtree(os.path.join(self.target_dir, f), True)
                    logging.info('> Removing %s' % (f))

                except:
                    raise

    def build(self):
        logging.info("Building %s for board: %s target: %s" % (self.settings["PROJ_NAME"], self.board_type, self.board["target"]))
        logging.info("Toolchain: %s" % (self.settings["TOOLCHAIN"]))

        self.pre_process()
        self.compile()
        self.link()
        self.post_process()

    def _get_fx4_compiler(self):
        # fx4 is a native host binary (built separately from src/FX4): resolve
        # it from PATH. the result is cached: the compiler is resolved once
        # per builder, not per script
        if not hasattr(self, '_fx4_compiler'):
            fx4 = shutil.which(FX4_COMPILER_COMMAND)

            if fx4 is None:
                raise BuildFailedException("fx4 not found on PATH: build and install fx4 before running the build")

            self._fx4_compiler = fx4

        return self._fx4_compiler

    def compile_fx(self):
        fx_files = self.list_fx_source()

        if not fx_files:
            return

        current_dir = os.getcwd()

        for fx in fx_files:
            d, f = os.path.split(fx)

            os.chdir(d)

            if f.endswith('.fx4'):
                # fx4 rewrites the extension in place: rainbow.fx4 -> rainbow.f4b
                logging.info("Compiling FX4: %s" % (f))

                status, output = run_command('"%s" %s' % (self._get_fx4_compiler(), f))

                if status != 0:
                    raise BuildFailedException("fx4 compile failed (%d) for %s: %s" % (status, f, output))

                output_file = f[:-len('.fx4')] + '.f4b'
                carray_file = output_file + '.carray'

            else:
                logging.info("Compiling FX: %s" % (f))

                status, output = run_command('%s %s' % (FX_COMPILER_COMMAND, f))

                if status != 0:
                    raise BuildFailedException("fx compile failed (%d) for %s: %s" % (status, f, output))

                output_file = f + 'b'
                carray_file = f + '.carray'

            # convert to C array
            with open(output_file, 'rb') as fxb:
                data = fxb.read()

            with open(carray_file, 'w') as fxb:
                for b in data:
                    fxb.write(f'{hex(b)},\n')

        os.chdir(current_dir)

    def pre_process(self):
        # get KV hashes and add to defines
        hashes = self.create_kv_hashes()

        for k, v in hashes.items():
            self.defines.append('%s=((catbus_hash_t32)%s)' % (k, v))

        # compile source FX files
        self.compile_fx()

    def get_libraries(self, current_libs={}):
        libs = current_libs

        for lib in self.libraries:
            if lib in current_libs:
                continue

            libs[lib] = get_project_builder(lib, target=self.board_type, root=self.paths)

            libs.update(libs[lib].get_libraries(current_libs=libs))

        return libs

    def build_libs(self):
        libs = self.get_libraries()

        for lib, builder in libs.items():
            logging.info("Building library %s" % (lib))
        
            builder.clean()
            builder.build()

    def compile(self):
        logging.info("Compiling %s" % (self.proj_name))

        # add colored diagnostic messages:
        # for some reason, *appending* will break some compilers:
        self.settings["C_FLAGS"].insert(0, "-fdiagnostics-color=always")

        # save working dir
        cwd = os.getcwd()

        # change to target dir
        os.chdir(self.target_dir)

        try:
            os.mkdir(self.settings["OBJ_DIR"])

        except OSError:
            pass

        try:
            os.mkdir(self.settings["DEP_DIR"])

        except OSError:
            pass

        multicore = True

        current_hash = self.create_source_hash()
        last_hash = self.get_source_hash_file()

        source_files = self.list_source()

        filtered_source_files = [f for f in source_files if f not in last_hash or last_hash[f] != current_hash[f]]

        # include paths and library defines don't depend on the source file:
        # resolve the projects once
        # tokens are collected in a list and joined so that every option stays
        # space separated: the compiler command is split by shlex, so a missing
        # space here produces 'gcc-DSOMETHING' rather than two arguments
        cmd_tokens = ['"' + self.settings["CC"] + '"']

        for include in self.includes:
            include_dir = get_project_builder(include, target=self.board_type, root=self.paths).target_dir

            cmd_tokens.append('-I%s' % (include_dir))

        for include in self.libraries:
            lib_proj = get_project_builder(include, target=self.board_type, root=self.paths)
            include_dirs = [lib_proj.target_dir]
            include_dirs.extend(lib_proj.source_dirs)

            # process directories to skip
            skips = []
            for d in include_dirs:
                for skip in self.skip_dirs:
                    if skip in d:
                        skips.append(d)

            include_dirs = [a for a in include_dirs if a not in skips]

            cmd_tokens.append('-D%s' % (include.upper()))

            for i in include_dirs:
                cmd_tokens.append('-I%s' % (i))

        # add extra source dirs to include
        for source_dir in self.source_dirs:
            cmd_tokens.append('-I%s' % (source_dir))

        for define in self.defines:
            cmd_tokens.append('-D%s' % (define))

        for flag in self.settings["C_FLAGS"]:
            cmd_tokens.append(flag)

        if uses_dep_files(self.settings):
            cmd_tokens.append('%(DEP_DIR)/%(SOURCE_FNAME).o.d')

        cmd_prefix = ' '.join(cmd_tokens) + ' '

        jobs = []

        for source_file in filtered_source_files:

            # get dir and filename components
            source_path, source_fname = os.path.split(source_file)

            # this is a bit of a hack to get somewhat sane source file
            # names in the __FILE__ macro, but still work with
            # the recursive build option.
            compile_path = source_file

            if source_path == os.getcwd():
                compile_path = source_fname

            cmd = cmd_prefix
                        
            if source_file.endswith('.s'):
                cmd += " -x assembler-with-cpp"

            cmd += ' -c %s ' % (compile_path)

            cmd += '-o ' + '%(OBJ_DIR)/%(SOURCE_FNAME).o' + ' '

            cmd = cmd.replace('%(OBJ_DIR)', self.settings["OBJ_DIR"])
            cmd = cmd.replace('%(SOURCE_FNAME)', source_fname)
            cmd = cmd.replace('%(BASE_DIR)', self.paths.base_dir)

            if uses_dep_files(self.settings):
                cmd = cmd.replace('%(DEP_DIR)', self.settings["DEP_DIR"])

            jobs.append((source_file, cmd))

        logging.info("Compiling %d source file(s)" % (len(jobs)))

        if multicore and len(jobs) > 1:
            # fork inside the target dir: the commands use relative paths
            pool = multiprocessing.Pool()
            results = pool.map(compile_file, jobs)
            pool.close()
            pool.join()

        else:
            results = [compile_file(job) for job in jobs]

        # report results in source order, not in the order the workers
        # finished, so diagnostics stay readable
        failed = []

        for source_file, status, output in sorted(results):
            logging.info("Compiling file %s" % (source_file))

            if output != '':
                logging.warning("\n" + output)

            if status != 0:
                logging.error("Compilation failed (%d): %s" % (status, source_file))
                failed.append(source_file)

        # update hash: files that didn't compile are not up to date, so they are
        # left out and retried on the next run
        self.update_source_hash_file(exclude=failed)

        # change back to working dir
        os.chdir(cwd)

        if failed:
            raise BuildFailedException("%d source file(s) failed to compile in %s:\n%s" % \
                                       (len(failed), self.proj_name, '\n'.join(failed)))

    def link(self):
        pass

    def post_process(self):
        pass


class ConfigBuilder(Builder):
    def __init__(self, *args, **kwargs):
        self.build_config = kwargs['build_config']
        del kwargs['build_config']

        root = kwargs.get('root')
        paths = root if isinstance(root, WorkspacePaths) else WorkspacePaths(root)

        # a build configuration is built in the workspace root
        super(ConfigBuilder, self).__init__(paths.root, **kwargs)

        self.proj_name = self.build_config['PROJ_NAME']
        self.fwid = self.build_config['FWID']

        self.app_builder = get_project_builder(self.build_config['BASE_PROJ'], target=self.board_type, root=self.paths)
            
        # change app's FWID to the config FWID
        self.app_builder.settings['FWID'] = self.fwid
        
        self.app_builder.settings['PROJ_NAME'] = self.build_config['PROJ_NAME']
        self.app_builder.settings['PROJ_VERSION'] = self.build_config['PROJ_VERSION']
        self.app_builder.settings['FULL_NAME'] = self.build_config['FULL_NAME']

        self.lib_builders = []
        for lib in self.build_config['LIBS']:
            builder = get_project_builder(lib, target=self.board_type, root=self.paths)

            self.lib_builders.append(builder)

    def clean(self):
        for builder in self.lib_builders:
            builder.clean()

        # the app project holds the objects and output of a config build (all of
        # them, when it is built as a host executable: see ExeBuilder)
        self.app_builder.clean()

        super(ConfigBuilder, self).clean()

    def build(self):
        logging.info("Building configuration %s for target: %s" % (self.proj_name, self.board_type))

        includes = []
        inits = []

        # build libraries
        for builder in self.lib_builders:
            builder.build()
            
            includes.extend(builder.settings["LIB_INCLUDES"])
            inits.append(builder.settings["LIB_INIT"])
            
            self.app_builder.libraries.append(builder.proj_name)


        self.app_builder.clean()

        lib_init_filename = os.path.join(self.app_builder.target_dir, LIB_INIT_FILENAME)

        lib_init = """
#include "sapphire.h"
"""
    
        for include in includes:
            lib_init += '\n#include "%s"\n' % (include)

        lib_init += """

void libs_v_init( void ){

"""

        for init in inits:
            if len(init) > 0:
                lib_init += '\n%s();\n' % (init)

        lib_init += '\n}\n'

        # create lib init file
        with open(lib_init_filename, 'w+') as f:
            f.write(lib_init)
        
        try:
            self.app_builder.build()

        except AppZipNotFound: # not a problem in config-driven builds
            pass

        if not uses_flash_image(self.app_builder.settings):
            # a host executable isn't a firmware image: nothing was packaged
            logging.info("Configuration %s: no firmware package (host target)" % (self.proj_name))
            return

        # make sure we have the firmware package dir
        try:
            os.makedirs(get_build_package_dir())

        except OSError:
            pass

        # update build date
        with open(os.path.join(get_build_package_dir(), firmware_package.PUBLISHED_AT_FILENAME), 'w') as f:
            f.write(util.now().isoformat())


class LibBuilder(Builder):
    def __init__(self, *args, **kwargs):
        super(LibBuilder, self).__init__(*args, **kwargs)

        try:
            self.includes.append(self.settings["OS_PROJECT"])
        except KeyError:
            pass

class OSBuilder(LibBuilder):
    def __init__(self, *args, **kwargs):
        super(OSBuilder, self).__init__(*args, **kwargs)

class HexBuilder(Builder):
    def __init__(self, *args, **kwargs):
        super(HexBuilder, self).__init__(*args, **kwargs)

    def link(self):
        logging.info("Linking %s" % (self.proj_name))

        # build command string
        # enclose in quotes so we can handle spaces in the command filepath
        cmd = '"' + self.settings["CC"] + '"'
        cmd += ' '

        for flag in self.settings["C_FLAGS"]:
            cmd += flag + ' '

        if uses_dep_files(self.settings):
            cmd += '%(DEP_DIR)/%(SOURCE_FNAME).o.d' + ' '

        # save working dir
        cwd = os.getcwd()

        # change to target dir
        os.chdir(self.target_dir)

        obj_dir = self.settings["OBJ_DIR"]

        source_files = self.list_source()

        # source object files
        for source in source_files:
            source_path, source_fname = os.path.split(source)
            cmd += obj_dir + '/' + source_fname + '.o' + ' '

        libraries = self.get_libraries()
        # included libraries
        for lib in libraries:
            lib_project = get_project_builder(lib, target=self.board_type, root=self.paths)

            # source object files
            for source in lib_project.list_source():
                source_path, source_fname = os.path.split(source)
                cmd += lib_project.target_dir + '/' + obj_dir + '/' + source_fname + '.o' + ' '

        lib_s = ' '.join(libraries)
        logging.info("Libraries: %s" % (lib_s))

        # linker flags
        for flag in self.settings["LINK_FLAGS"]:
            cmd += flag + ' '

        cmd = cmd.replace('%(OBJ_DIR)', obj_dir)
        if uses_dep_files(self.settings):
            cmd = cmd.replace('%(DEP_DIR)', self.settings["DEP_DIR"])
        # cmd = cmd.replace('%(SOURCE_FNAME)', self.proj_name)
        cmd = cmd.replace("%(LINKER_SCRIPT)", os.path.join(self.settings_dir, self.settings["LINKER_SCRIPT"]))
        cmd = cmd.replace("%(APP_NAME)", self.settings["PROJ_NAME"])
        cmd = cmd.replace("%(TARGET_DIR)", self.target_dir)
        cmd = cmd.replace('%(BASE_DIR)', self.paths.base_dir)

        # replace windows path separators with unix
        cmd = cmd.replace('\\', '/')

        status, output = run_command(cmd)

        if status != 0:
            # change back to working dir before bailing out
            os.chdir(cwd)

            raise BuildFailedException("link failed (%d): %s" % (status, self.proj_name))

        logging.info("Generating output files")

        if self.settings["TOOLCHAIN"] == "AVR":
            runcmd(binutil(self.settings, 'avr-objcopy') + ' -O ihex -R .eeprom main.elf main.hex')
            runcmd(binutil(self.settings, 'avr-size') + ' -B main.elf')
            runcmd(binutil(self.settings, 'avr-objdump') + ' -h -S -l main.elf', tofile='main.lss')
            runcmd(binutil(self.settings, 'avr-nm') + ' -n main.elf', tofile='main.sym')

        elif self.settings["TOOLCHAIN"] == "ARM":
            runcmd(binutil(self.settings, 'arm-none-eabi-objcopy') + ' -O ihex -R .eeprom main.elf main.hex')
            runcmd(binutil(self.settings, 'arm-none-eabi-size') + ' -B main.elf')
            runcmd(binutil(self.settings, 'arm-none-eabi-objdump') + ' -h -S -l main.elf', tofile='main.lss')
            runcmd(binutil(self.settings, 'arm-none-eabi-nm') + ' -n main.elf', tofile='main.sym')

        elif self.settings["TOOLCHAIN"] == "XTENSA":
            runcmd(binutil(self.settings, 'xtensa-lx106-elf-size') + ' -B main.elf')
            runcmd(binutil(self.settings, 'xtensa-lx106-elf-nm') + ' -n main.elf', tofile='main.sym')
            # runcmd(binutil(self.settings, 'xtensa-lx106-elf-objdump') + ' -h -S -l main.elf', tofile='main.lss')

        elif self.settings["TOOLCHAIN"] in ["ESP32", "ESP32_bootloader"]:
            runcmd(binutil(self.settings, 'xtensa-esp32-elf-size') + ' -B main.elf')
            runcmd(binutil(self.settings, 'xtensa-esp32-elf-nm') + ' -n main.elf', tofile='main.sym')
            # runcmd(binutil(self.settings, 'xtensa-esp32-elf-objdump') + ' -h -S -l main.elf', tofile='main.lss')

        elif self.settings["TOOLCHAIN"] in ["ESP32S3", "ESP32S3_bootloader"]:
            runcmd(binutil(self.settings, 'xtensa-esp32s3-elf-size') + ' -B main.elf')
            runcmd(binutil(self.settings, 'xtensa-esp32s3-elf-nm') + ' -n main.elf', tofile='main.sym')
            
        else:
            raise Exception("Unsupported toolchain")

        # convert to bin
        if self.settings["TOOLCHAIN"] in ["ESP32", "ESP32_bootloader"]:
            # esptool.main('--chip esp32 elf2image --flash_mode dio --flash_freq 40m --flash_size 4MB --elf-sha256-offset 0xb0 -o main.bin main.elf'.split())
            esptool.main('--chip esp32 elf2image --flash_mode dio --flash_freq 40m --flash_size 4MB -o main.bin main.elf'.split())
            ih = IntelHex()
            ih.loadbin('main.bin', offset=0x00000)
            ih.write_hex_file('main.hex')

        elif self.settings["TOOLCHAIN"] in ["ESP32S3", "ESP32S3_bootloader"]:
            esptool.main('--chip esp32s3 elf2image --flash_mode dio --flash_freq 40m --flash_size 16MB -o main.bin main.elf'.split())
            ih = IntelHex()
            ih.loadbin('main.bin', offset=0x00000)
            ih.write_hex_file('main.hex')

        elif self.settings["TOOLCHAIN"] == "XTENSA":
            esptool.main('elf2image -o image -ff 40m -fm dio -fs 4MB main.elf'.split())

            # create binary image
            # often, the ESP8266 loads in two images, one at 0x00000000, and one at 0x00010000.
            # we're just going to combine the two so we just have the one image.
            ih = IntelHex()
            
            ih.loadbin('image0x00000.bin', offset=0x00000)
            try:
                # non bootloader builds will load irom to 0x10000
                ih.loadbin('image0x10000.bin', offset=0x10000)

            except IOError:
                # bootloader builds will load irom to 0x12000
                # however, the entire binary file is offset. so we don't
                # need the extra 0x2000 length here.
                try:
                    ih.loadbin('image0x12000.bin', offset=0x10000)

                except IOError:
                    # sometimes we might not have this file at all
                    pass

            ih.tobinfile('main.bin')
            ih.write_hex_file('main.hex')

        # change back to working dir
        os.chdir(cwd)


class AppBuilder(HexBuilder):
    def __init__(self, *args, **kwargs):
        super(AppBuilder, self).__init__(*args, **kwargs)

        # insert OS first
        try:
            self.libraries.insert(0, self.settings["OS_PROJECT"])
        except KeyError:
            pass

    def merge_hex(self, hex1, hex2, target):
        ih = IntelHex(hex1)
        ih2 = IntelHex(hex2)

        ih.merge(ih2, overlap='replace')

        ih.write_hex_file(target)

    def post_process(self):
        logging.info("Processing binaries")

        fw_info_fmt = '<I16s128s16s128s16s32sII'

        # save original dir
        cwd = os.getcwd()

        # change to target dir
        os.chdir(self.target_dir)
    

        if self.settings["TOOLCHAIN"] in ["ESP32", "ESP32S3"]:
            # same image format on both parts: walk the segment table to find
            # the segment that carries the fw_info block
            with open("main.bin", 'rb') as f:
                original_image = bytearray(f.read())

            # iterate segment headers
            # image header at offsset 0
            # offset 1 contains segment count
            # first starts at offset 24
            segment_count = original_image[1]
            offset = 24

            while segment_count > 0:
                segment_count -= 1
                segment_header = struct.unpack('<LL', original_image[offset:offset + 8])
                offset += 8
                segment_length = segment_header[1]

                if segment_header[0] == int(self.settings["FW_INFO_ADDR"], 16):
                    fw_info_addr = offset

                offset += segment_length

        else:
            fw_info_addr = int(self.settings["FW_INFO_ADDR"], 16)

        ih = IntelHex('main.hex')

        starting_offset = ih.minaddr()

        fwid = uuid.UUID('{' + self.settings["FWID"] + '}')

        # get KV meta start
        kv_meta_addr = fw_info_addr + struct.calcsize(fw_info_fmt)

        if self.settings['TOOLCHAIN'] in ['ARM', 'XTENSA', 'ESP32', 'ESP32S3', 'ESP32_bootloader']:
            kv_meta_len = KVMetaFieldWidePtr().size()

        else:
            kv_meta_len = KVMetaField().size()

        bindata = ih.tobinstr()

        kv_meta_data = []
        kv_opt_data = []

        opt_section = False
        
        while True:
            addr = kv_meta_addr - starting_offset
            kv_meta_s = bindata[addr:addr + kv_meta_len]

            try:
                if self.settings['TOOLCHAIN'] in ['ARM', 'XTENSA', 'ESP32', 'ESP32S3', 'ESP32_bootloader']:
                    kv_meta = KVMetaFieldWidePtr().unpack(kv_meta_s)

                else:
                    kv_meta = KVMetaField().unpack(kv_meta_s)

            except UnicodeDecodeError:
                logging.error("KV unpacking failed at: 0x%0x" % (addr))
                raise

            # compute hash and repack into binary
            kv_meta.hash = catbus_string_hash(str(kv_meta.param_name))

            ih.puts(kv_meta_addr, kv_meta.pack())

            kv_meta_addr += kv_meta_len

            if kv_meta.param_name == "kvstart":
                continue

            elif kv_meta.param_name == "kvend":
                continue

            elif kv_meta.param_name == "kvoptstart":
                opt_section = True

            elif kv_meta.param_name == "kvoptend":
                break

            elif not opt_section: # skip optional meta data
                kv_meta_data.append(kv_meta)

            elif opt_section:
                kv_opt_data.append(kv_meta)

        kv_meta_by_hash = {}

        logging.info("Hash type: FNV1A_32")

        # create lookups by 32 bit hash
        index = 0
        for kv in kv_meta_data:
            hash32 = fnv1a_32(kv.param_name.encode('utf-8'))

            if hash32 in kv_meta_by_hash:
                raise Exception("Hash collision! %s 0x%lx -> %s" % (kv.param_name, hash32, kv_meta_by_hash[hash32][0].param_name))

            kv_meta_by_hash[hash32] = (kv, index)

            index += 1

        # sort indexes
        sorted_hashes = sorted(kv_meta_by_hash.keys())

        # create binary look up table
        kv_index = bytes()
        for a in sorted_hashes:
            try:
                kv_index += struct.pack('<LH', a, kv_meta_by_hash[a][1])
            except struct.error:
                logging.error(f'Index lookup table creation failed with {len(sorted_hashes)} items')
                raise

        # get temp size with index and 16 bit crc
        temp_size = ih.maxaddr() - ih.minaddr() + 1 + len(kv_index) + 2

        # pad to 32 bits, taking into account 16 bit crc
        padding = 4 - temp_size % 4
        ih.puts(ih.maxaddr() + 1, '\0' * padding)
                
        # write index to end of hex file
        kv_index_addr = ih.maxaddr() + 1
        ih.puts(kv_index_addr, kv_index)

        size = ih.maxaddr() - ih.minaddr() + 1

        # get os info
        try:
            os_project = get_project_builder(self.settings["OS_PROJECT"], target=self.board_type, root=self.paths)
        except KeyError:
            os_project = ""

        # create firmware info structure
        fw_info = struct.pack(fw_info_fmt,
                                size,
                                fwid.bytes,
                                os_project.proj_name.encode('utf-8'),
                                os_project.version.encode('utf-8'),
                                self.settings['PROJ_NAME'].encode('utf-8'),
                                self.version.encode('utf-8'),
                                self.board_type.encode('utf-8'),
                                kv_index_addr,
                                len(kv_index))

        # insert fw info into hex
        ih.puts(fw_info_addr, fw_info)

        # compute crc
        crc_func = crcmod.predefined.mkCrcFun('crc-aug-ccitt')

        if self.settings["TOOLCHAIN"] not in ["ESP32", "ESP32S3", "ESP32_bootloader"]:
            crc = crc_func(ih.tobinstr())
            ih.puts(ih.maxaddr() + 1, struct.pack('>H', crc))

            logging.info("crc: 0x%x" % (crc))

            size = ih.maxaddr() - ih.minaddr() + 1
            assert size % 4 == 0

        ih.write_hex_file('main.hex')
        ih.tobinfile('firmware.bin')

        if self.settings["TOOLCHAIN"] in ["ESP32", "ESP32S3", "ESP32_bootloader"]:
            with open("firmware.bin", 'rb') as f:
                firmware_image = bytearray(f.read())

            checksum_location = (len(original_image) - 32) - 1
            # print(hex(checksum_location))
            offset = (16 - checksum_location % 16)
            
            if checksum_location == 0:
                checksum_location += 16

            else:
                checksum_location += offset

            assert checksum_location % 16 == 0

            checksum_location -= 1
            # print(hex(checksum_location))

            # disable SHA256 hash check in bootloader
            firmware_image[0x17] = 0

            # save file
            with open("firmware.bin", 'wb') as f:
                f.write(firmware_image)


            # now ask esptool for the correct checksum, since the actual algorithm isn't documented and I
            # don't feel like reverse engineering it.            
            
            # redirect stdout
            backup_stdout = sys.stdout
            sys.stdout = StringIO()

            # run esptool to get image info
            esptool_chip = 'esp32s3' if self.settings["TOOLCHAIN"] == "ESP32S3" else 'esp32'
            esptool.main(f'--chip {esptool_chip} image_info firmware.bin'.split())

            # capture stdout
            image_info = sys.stdout.getvalue()
                
            # restore stdout
            sys.stdout = backup_stdout

            # print(image_info)

            # get checksum
            
            for line in image_info.split('\n'):
                if not line.startswith('Checksum'):
                    continue

                
                if line.find('invalid') >= 0:
                    line = line.replace('(', '')
                    line = line.replace(')', '')
                    checksum = int(line.split()[5], 16)
                    
                else:
                    checksum = int(line.split()[1], 16)

                break

            firmware_image[checksum_location] = checksum

            logging.info("ESP32 checksum: 0x%02x" % (checksum))

            # append CRC
            crc = crc_func(firmware_image)
            logging.info("crc: 0x%x" % (crc))
            firmware_image += bytes(struct.pack('>H', crc))

            with open("firmware.bin", 'wb') as f:
                f.write(firmware_image)

        # create firmware package
        try:
            package = get_firmware_package(self.settings['PROJ_NAME'])
        except FirmwarePackageNotFound:
            package = FirmwarePackage(self.settings['PROJ_NAME'])

        package.FWID = self.settings['FWID']

        # get loader info
        try:
            loader_project = get_project_builder(self.settings["LOADER_PROJECT"], target=self.board_type, root=self.paths)

            if self.settings["TOOLCHAIN"] == "XTENSA":
                if package.FWID.replace('-', '') == CHROMATRON_ESP_UPGRADE_4MB_FWID:
                    pass

                else:
                    # create loader image
                    with open(os.path.join(loader_project.target_dir, "main.bin"), 'rb') as f:
                        loader_image = f.read()

                    # sanity check
                    if loader_image[0] != 0xE9:
                        raise Exception("invalid esp bootloader image")

                    bootloader_size = int(loader_project.settings["FW_START_OFFSET"], 16)

                    # pad bootloader
                    loader_image += bytearray((bootloader_size - len(loader_image) % bootloader_size) * [0])

                    with open("firmware.bin", 'rb') as f:
                        firmware_image = f.read()

                    if firmware_image[0] != 0xE9:
                        raise Exception("invalid esp firmware image")
                
                    # include length for CRC in combined image:
                    combined_image = loader_image + firmware_image + bytearray([0,0])

                    # need to pad to sector length
                    combined_image += bytearray((4096 - (len(combined_image) % 4096)) * [0xff])

                    size = len(combined_image)

                    # # write a combined image suitable for esptool
                    # with open("esptool_image.bin", 'wb') as f:
                    #     f.write(combined_image)

                    # kv_index_addr += len(loader_image)

                    # the esp8266 is so very very special so we update the fwinfo section:
                    fw_info = struct.pack(fw_info_fmt,
                                    size,
                                    fwid.bytes,
                                    os_project.proj_name.encode('utf-8'),
                                    os_project.version.encode('utf-8'),
                                    self.settings['PROJ_NAME'].encode('utf-8'),
                                    self.version.encode('utf-8'),
                                    self.board_type.encode('utf-8'),
                                    kv_index_addr,
                                    len(kv_index))

                    
                    fw_info_addr += len(loader_image)
                    fw_info_len = len(fw_info)

                    # convert back to bytearray because Python really, really wants to get you to use bytes() for some reason.
                    combined_image = bytearray(combined_image)

                    # insert fwinfo into binary
                    combined_image[fw_info_addr: fw_info_addr + fw_info_len] = fw_info

                    # attach CRC
                    crc = crc_func(combined_image[:-2])
                    combined_image[size - 2:] = bytearray(struct.pack('>H', crc))

                
                    # append MD5
                    md5 = hashlib.md5(combined_image)
                    combined_image += md5.digest()

                    logging.info(f'Image MD5: {md5.hexdigest()}')
                    logging.info("crc: 0x%x" % (crc))

                    with open("firmware.bin", 'wb') as f:
                        f.write(combined_image)

                    # prepend length (not counting the length field itself or the MD5 - the actual FW length)
                    # combined_image = struct.pack('<L', len(combined_image) - 16) + combined_image

                    if package.FWID.replace('-', '') == CHROMATRON_ESP_UPGRADE_1MB_FWID:
                        assert 'extra_files' in self.board and 'wifi_firmware.bin' in self.board['extra_files']

                        MAX_ESP8266_LEGACY_IMAGE_SIZE = (384 * 1024)

                        if len(combined_image) > MAX_ESP8266_LEGACY_IMAGE_SIZE:
                            raise Exception(f"Image size exceeds partition length: {len(combined_image)} > {MAX_ESP8266_LEGACY_IMAGE_SIZE}")

                        logging.info(f'!!! Upgrade image size: {len(combined_image)} fits within partition size: {MAX_ESP8266_LEGACY_IMAGE_SIZE}')

                        with open("wifi_firmware.bin", 'wb') as f:
                            f.write(combined_image)

            else:
                # create loader image
                loader_hex = os.path.join(loader_project.target_dir, "main.hex")
                try:
                    self.merge_hex('main.hex', loader_hex, 'loader_image.hex')
                
                except IOError:
                    logging.info("Loader image not found, cannot create loader_image.hex")

                except Exception as e:
                    logging.exception(e)

        except KeyError:
            logging.info("Loader project not found, cannot create loader_image.hex")

        
        if package.FWID.replace('-', '') == CHROMATRON_ESP_UPGRADE_1MB_FWID:
            logging.warning("Special handling for ESP8266 upgrade on Chromatron Classic")
            coproc_package = get_firmware_package('coprocessor')

            try:
                coproc_image = coproc_package.images['coprocessor']['firmware.bin']

            except KeyError:
                logging.error("Must build coprocessor firmware first!")
                sys.exit(-1)

            coproc_version = coproc_package.manifest['targets']['coprocessor']['firmware.bin']['version']
            
            package.add_image('firmware.bin', coproc_image, self.board_type, coproc_version)

        else:
            # open firmware.bin from filesystem
            with open("firmware.bin", 'rb') as f:
                firmware_image = bytearray(f.read())

            package.add_image('firmware.bin',firmware_image, self.board_type, self.version)
            
        if 'extra_files' in self.board:
            for file in self.board['extra_files']:
                package.add_image(file, None, self.board_type, self.version)

        package.save()


        logging.info("size: %d" % (size))
        logging.info("fwid: %s" % (fwid))
        logging.info("fwinfo: %x" % (fw_info_addr))
        logging.info("kv index count: %d" % (len(sorted_hashes)))
        logging.info("kv index len: %d" % (len(kv_index)))
        logging.info("kv index addr: 0x%0x" % (kv_index_addr))
        logging.info("kv opt count: %d" % (len(kv_opt_data)))
        logging.info("os name: %s" % (os_project.proj_name))
        logging.info("os version: %s" % (os_project.version))
        logging.info("app name: %s" % (self.settings['PROJ_NAME']))
        logging.info("app version: %s" % (self.version))


        logging.info("Package dir: %s" % (get_build_package_dir()))


class LoaderBuilder(HexBuilder):
    def __init__(self, *args, **kwargs):
        super(LoaderBuilder, self).__init__(*args, **kwargs)

        try:
            self.libraries.insert(0, self.settings["OS_PROJECT"])
        except KeyError:
            pass

        for lib in self.libraries:
            self.includes.append(lib)

        self.libraries = list()

        try:
            self.includes.append(self.settings["OS_PROJECT"])
        except KeyError:
            pass

        if "LOADER_ADDRESS" in self.settings:
            self.settings["LINK_FLAGS"].append("-Wl,--section-start=.text=%s" % (self.settings["LOADER_ADDRESS"]))

class ARMLoaderBuilder(HexBuilder):
    def __init__(self, *args, **kwargs):
        super(ARMLoaderBuilder, self).__init__(*args, **kwargs)

        try:
            self.libraries.insert(0, self.settings["OS_PROJECT"])
        except KeyError:
            pass

        try:
            self.includes.append(self.settings["OS_PROJECT"])
        except KeyError:
            pass

class ESP8266LoaderBuilder(ARMLoaderBuilder):
    def __init__(self, *args, **kwargs):
        super(ESP8266LoaderBuilder, self).__init__(*args, **kwargs)

class ESP32LoaderBuilder(ARMLoaderBuilder):
    def __init__(self, *args, **kwargs):
        super(ESP32LoaderBuilder, self).__init__(*args, **kwargs)

class ExeBuilder(Builder):
    # Builds a host executable: every library is compiled from source into this
    # project's object directory and linked into one binary. There is no flash
    # image, so none of the HexBuilder post processing (ihex, firmware info, kv
    # meta index, firmware package) applies.
    def __init__(self, *args, **kwargs):
        super(ExeBuilder, self).__init__(*args, **kwargs)

        # don't mutate the settings lists: they are the ones we parsed
        self.libraries = list(self.libraries)
        self.includes = list(self.includes)

        # insert OS first
        try:
            os_project = self.settings["OS_PROJECT"]

            if os_project not in self.libraries:
                self.libraries.insert(0, os_project)

        except KeyError:
            pass

        # we compile the libraries ourselves, so the whole dependency closure
        # has to be here, not just the libraries this project names
        self.libs = dict()

        for name, builder in sorted(self.get_libraries().items()):
            self.lib_project(name, builder)

    def lib_project(self, name, builder=None):
        # cache the library builders: listing sources, headers and fx files walks
        # the closure repeatedly
        if name not in self.libs:
            if builder is None:
                builder = get_project_builder(name, target=self.board_type, root=self.paths)

            self.libs[name] = builder

            if name not in self.libraries:
                self.libraries.append(name)

        return self.libs[name]

    def list_source(self):
        source_files = []
        objects = dict()

        def add_source(fname):
            # every source is compiled to obj/<basename>.o: two libraries can't
            # use the same file name
            obj = os.path.basename(fname) + '.o'

            if obj in objects and objects[obj] != fname:
                raise BuildFailedException("source file name collision in %s: %s and %s both build %s" % \
                                           (self.proj_name, objects[obj], fname, obj))

            objects[obj] = fname

            if fname not in source_files:
                source_files.append(fname)

        for lib in sorted(self.libraries):
            for fname in self.lib_project(lib).list_source():
                add_source(fname)

        for d in self.source_dirs:
            for f in self.listdir(d):
                if f.endswith('.c') or f.endswith('.cpp') or f.endswith('.s') or f.endswith('.S'):
                    add_source(os.path.join(d, f))

        return source_files

    def list_fx_source(self):
        # FX files live in the libraries too: lib_chromatron/graphics.c includes
        # rainbow.fx.carray, which is generated from rainbow.fx
        fx_files = super(ExeBuilder, self).list_fx_source()

        for lib in sorted(self.libraries):
            for fname in self.lib_project(lib).list_fx_source():
                if fname not in fx_files:
                    fx_files.append(fname)

        return fx_files

    def link(self):
        logging.info("Linking %s" % (self.proj_name))

        # build command string
        cmd = '"' + self.settings["CC"] + '"'
        cmd += ' '

        for flag in self.settings["C_FLAGS"]:
            cmd += flag + ' '

        if uses_dep_files(self.settings):
            # the compiler flags end with -MF: it needs an argument, and
            # without one it would swallow the first object file
            cmd += '%(DEP_DIR)/%(APP_NAME).d' + ' '

        # save working dir
        cwd = os.getcwd()

        # change to target dir
        os.chdir(self.target_dir)

        obj_dir = self.settings["OBJ_DIR"]

        source_files = self.list_source()

        # source object files
        for source in source_files:
            source_path, source_fname = os.path.split(source)
            cmd += obj_dir + '/' + source_fname + '.o' + ' '

        # linker flags
        for flag in self.settings["LINK_FLAGS"]:
            cmd += flag + ' '

        cmd = cmd.replace('%(OBJ_DIR)', obj_dir)

        if uses_dep_files(self.settings):
            cmd = cmd.replace('%(DEP_DIR)', self.settings["DEP_DIR"])

        cmd = cmd.replace("%(LINKER_SCRIPT)", os.path.join(self.settings_dir, self.settings["LINKER_SCRIPT"]))
        cmd = cmd.replace("%(APP_NAME)", self.settings["PROJ_NAME"])
        cmd = cmd.replace("%(TARGET_DIR)", self.target_dir)
        cmd = cmd.replace('%(BASE_DIR)', self.paths.base_dir)

        # replace windows path separators with unix
        cmd = cmd.replace('\\', '/')

        status, output = run_command(cmd)

        # change back to working dir
        os.chdir(cwd)

        if status != 0:
            raise BuildFailedException("link failed (%d): %s" % (status, self.proj_name))

    def post_process(self):
        if self.settings["TOOLCHAIN"] != SIM_TOOLCHAIN:
            return

        elf = os.path.join(self.target_dir, 'main.elf')

        if not os.path.exists(elf):
            logging.warning("no main.elf was produced")
            return

        logging.info("Generating output files")

        # save working dir: the binutils below are run on relative paths, in the
        # project dir, like the other builders do
        cwd = os.getcwd()

        os.chdir(self.target_dir)

        try:
            runcmd(binutil(self.settings, 'size') + ' -B main.elf')
            runcmd(binutil(self.settings, 'nm') + ' -n main.elf', tofile='main.sym')

        finally:
            os.chdir(cwd)

        # the firmware build stamps each KV meta entry's hash into the image
        # (HexBuilder.post_process); the host build never runs that, so do it
        # here.  Fixed lookups survive without it (the sim builds its hash
        # index from the entry names at runtime), but optional
        # (KV_SECTION_OPT) entries are matched by their stored hash field,
        # which is still zero in the linked ELF, so they are never found by
        # hash (catbus get_keys fails with KEY_NOT_FOUND for them).
        self.stamp_kv_hashes(elf)

        # the firmware build stamps a packed fw_info_t into the program
        # image at FW_INFO_ADDRESS (AppBuilder.post_process); the sim's
        # program image is the host ELF itself, so embed it there and the
        # OS reads it from program rodata via FW_INFO_BASE (fwinfo.h)
        self.stamp_fwinfo(elf)

    def stamp_fwinfo(self, elf):
        fw_info_fmt = '<I16s128s16s128s16s32sII'

        # same version strings the firmware build stamps
        try:
            os_project = get_project_builder(self.settings["OS_PROJECT"], target=self.board_type, root=self.paths)

            os_name = os_project.proj_name
            os_version = os_project.version

        except KeyError:
            os_name = ''
            os_version = ''

        # the sim has no flash image; the ELF is the executable image,
        # so use its size as the firmware length
        fw_info = struct.pack(
            fw_info_fmt,
            os.path.getsize(elf),
            uuid.UUID('{' + self.settings["FWID"] + '}').bytes,
            os_name.encode('utf-8'),
            os_version.encode('utf-8'),
            self.settings['PROJ_NAME'].encode('utf-8'),
            self.version.encode('utf-8'),
            self.board_type.encode('utf-8'),
            0,  # kv_index_addr: the sim builds the KV hash index from the
            0)  # kv_index_len:  .kv_meta section at runtime (kv_v_init)

        with open(elf, 'rb') as f:
            data = bytearray(f.read())

        if data[:4] != b'\x7fELF' or data[4] != 2:
            raise BuildFailedException("not an ELF64 file: %s" % (elf))

        loc = self._elf_symbol_offset(data, 'sim_fwinfo_storage')

        if loc is None:
            raise BuildFailedException("sim_fwinfo_storage symbol not found in %s" % (elf))

        off, size = loc

        if size < len(fw_info):
            raise BuildFailedException("sim_fwinfo_storage is too small in %s: %d < %d bytes" % (elf, size, len(fw_info)))

        data[off:off + len(fw_info)] = fw_info

        with open(elf, 'wb') as f:
            f.write(data)

        logging.info("fw info stamped: %s (%s %s, %s %s)" % (elf, self.settings['PROJ_NAME'], self.version, os_name, os_version))

    @staticmethod
    def _elf_symbol_offset(data, name):
        # file offset and size of a symbol in a file-backed (PROGBITS)
        # section of an ELF64 file, or None

        shoff, = struct.unpack_from('<Q', data, 0x28)
        shentsize, shnum, shstrndx = struct.unpack_from('<HHH', data, 0x3A)

        sections = []

        for i in range(shnum):
            off = shoff + i * shentsize
            name_off, sh_type = struct.unpack_from('<II', data, off)
            sh_addr, sh_fileoff, sh_size = struct.unpack_from('<QQQ', data, off + 0x10)
            sh_link, _sh_info = struct.unpack_from('<II', data, off + 0x28)
            sh_entsize, = struct.unpack_from('<Q', data, off + 0x38)
            sections.append([name_off, sh_type, sh_addr, sh_fileoff, sh_size, sh_link, sh_entsize])

        str_off, = struct.unpack_from('<I', data, shoff + shstrndx * shentsize)

        # SHT_PROGBITS = 1, SHT_SYMTAB = 2
        for sec in sections:
            if sec[1] != 2:
                continue

            sym_str_off = sections[sec[5]][3]
            entsize = sec[6] or 24

            for j in range(sec[4] // entsize):
                off = sec[3] + j * entsize
                st_name, = struct.unpack_from('<I', data, off)
                st_shndx, = struct.unpack_from('<H', data, off + 6)
                st_value, st_size = struct.unpack_from('<QQ', data, off + 8)

                if data[sym_str_off + st_name:sym_str_off + st_name + 64].split(b'\0')[0] != name.encode('ascii'):
                    continue

                if st_shndx == 0 or st_shndx >= len(sections) or sections[st_shndx][1] != 1:
                    return None

                target = sections[st_shndx]

                return target[3] + (st_value - target[2]), st_size

        return None

    def stamp_kv_hashes(self, elf):
        # kv_meta_t on a 64-bit host, __attribute__((packed, aligned(4))):
        #   type(1) array_len(1) flags(1) ptr(8) handler(8) name(32) hash(4) padding(1)
        kv_meta_size = 56
        off_name = 19
        off_hash = 51

        with open(elf, 'rb') as f:
            data = bytearray(f.read())

        if data[:4] != b'\x7fELF' or data[4] != 2:
            raise BuildFailedException("not an ELF64 file: %s" % (elf))

        shoff, = struct.unpack_from('<Q', data, 0x28)
        shentsize, shnum, shstrndx = struct.unpack_from('<HHH', data, 0x3A)

        def shdr(i):
            return shoff + i * shentsize

        # sh_offset is 64 bits in ELF64
        str_off, = struct.unpack_from('<Q', data, shdr(shstrndx) + 0x18)

        # the sim linker script places the KV regions inside .data
        sec = None
        for i in range(shnum):
            off = shdr(i)
            name_off, = struct.unpack_from('<I', data, off)
            sec_name = data[str_off + name_off:str_off + name_off + 64].split(b'\0')[0]

            if sec_name == b'.data':
                sec = struct.unpack_from('<QQ', data, off + 0x18)

        if sec is None:
            raise BuildFailedException(".data section not found in %s" % (elf))

        sec_off, sec_size = sec

        def entry_name(entry):
            raw = entry[off_name:off_name + 32]

            nul = raw.find(b'\0')

            if nul <= 0:
                return None

            name = raw[:nul]

            if not all(0x20 <= b < 0x7f for b in name):
                return None

            return name.decode('ascii')

        # walk the same region HexBuilder.post_process does, from the
        # "kvstart" marker to the "kvoptend" marker
        pos = data.find(b'kvstart\0', sec_off, sec_off + sec_size)

        if pos < 0:
            raise BuildFailedException("kvstart marker not found in %s" % (elf))

        start = pos - off_name

        if start < sec_off or entry_name(bytes(data[start:start + kv_meta_size])) != 'kvstart':
            raise BuildFailedException("kvstart entry does not parse as a kv_meta_t in %s" % (elf))

        stamped = 0
        changed = 0

        for i in range(4096):
            off = start + i * kv_meta_size

            if off + kv_meta_size > sec_off + sec_size:
                raise BuildFailedException("ran past end of .data before the kvoptend marker in %s" % (elf))

            name = entry_name(bytes(data[off:off + kv_meta_size]))

            if name is None:
                raise BuildFailedException("invalid kv meta entry name at offset %d in %s" % (off - sec_off, elf))

            hash32 = catbus_string_hash(name)
            old_hash, = struct.unpack_from('<I', data, off + off_hash)

            if old_hash != hash32:
                struct.pack_into('<I', data, off + off_hash, hash32)
                changed += 1

            stamped += 1

            if name == 'kvoptend':
                break
        else:
            raise BuildFailedException("kvoptend marker not found in %s" % (elf))

        if changed > 0:
            with open(elf, 'wb') as f:
                f.write(data)

        logging.info("kv hashes stamped: %d entries, %d updated in %s" % (stamped, changed, elf))


def get_build_configs(root=None):
    paths = root if isinstance(root, WorkspacePaths) else WorkspacePaths(root)

    build_configs = {}

    # open/create firmware ID file
    try:
        fwid_f = open(paths.build_configs_fwid_file, 'r')

    except IOError:
        # create file
        fwid_f = open(paths.build_configs_fwid_file, 'w+')
    
    try:
        fwids = json.loads(fwid_f.read())

    except ValueError:
        fwids = {}

    fwid_f.close()


    for filename in os.listdir(paths.build_configs_dir):
        # skip hidden files
        if filename.startswith('.'):
            continue

        filepath = os.path.join(paths.build_configs_dir, filename)
        
        parser = configparser.ConfigParser()

        try:
            parser.read(filepath)

        except configparser.MissingSectionHeaderError:
            continue

        for section in parser.sections():
            try:
                proj_name       = section
                proj_version    = parser.get(section, 'proj_version')
                base_proj       = parser.get(section, 'base_proj')

                try:
                    full_name   = parser.get(section, 'full_name')

                except configparser.NoOptionError:
                    full_name   = proj_name                

                try:
                    libs        = parser.get(section, 'libs').split(',')

                except configparser.NoOptionError:
                    libs = []

                # trim whitespace
                libs = [lib.strip() for lib in libs]

                if proj_name in build_configs:
                    raise KeyError("Duplicate project name in build config: %s" % (proj_name))

                # try to get firmware ID
                # create if not found
                if proj_name not in fwids:
                    fwids[proj_name] = str(uuid.uuid4())

                    print("Created FWID %s for project: %s" % (fwids[proj_name], proj_name))
                    
                    # save to file
                    with open(paths.build_configs_fwid_file, 'w+') as f:
                        f.write(json.dumps(fwids))

                build_configs[proj_name] = {'PROJ_NAME': proj_name,
                                            'PROJ_VERSION': proj_version,
                                            'FULL_NAME': full_name,
                                            'FWID': fwids[proj_name],
                                            'BASE_PROJ': base_proj,
                                            'LIBS': libs}

            except configparser.NoOptionError:
                pass


    return build_configs

def get_project_name(settings_data):
    # a project manifest carries a name, a firmware ID and a build type.
    # this also rejects the per-board defaults files in targets/, which are
    # named settings.json but describe a target rather than a project, and the
    # unrendered manifest in the project template.
    if 'FWID' not in settings_data:
        return None

    if 'BUILD_TYPE' not in settings_data:
        return None

    try:
        proj_name = settings_data['PROJ_NAME']

    except KeyError:
        return None

    if proj_name == PROJECT_NAME_PLACEHOLDER:
        return None

    return str(proj_name)

def discover_projects(root):
    # scan a workspace recursively for project manifests.
    # returns (projects, conflicts): PROJ_NAME -> project dir, and the names
    # that more than one manifest claims
    projects = {}
    conflicts = {}

    root = os.path.abspath(root)

    for dirpath, dirnames, filenames in os.walk(root):
        # prune before descending
        dirnames[:] = [d for d in dirnames
                       if not d.startswith('.')
                       and d not in DISCOVERY_SKIP_DIRS
                       and not d.startswith(DISCOVERY_SKIP_PREFIXES)]

        if SETTINGS_FILE not in filenames:
            continue

        try:
            with open(os.path.join(dirpath, SETTINGS_FILE), 'r') as f:
                settings_data = json.loads(f.read())

        except (IOError, OSError, ValueError):
            continue

        proj_name = get_project_name(settings_data)

        if proj_name is None:
            continue

        if proj_name in projects:
            conflicts.setdefault(proj_name, [projects.pop(proj_name)]).append(dirpath)
            continue

        projects[proj_name] = dirpath

    return projects, conflicts

class ProjectIndex(object):
    # the projects available in a workspace, discovered from its own folder
    def __init__(self, paths):
        self.paths = paths

        self._projects = None
        self._conflicts = dict()

    def _scan(self):
        if self._projects is None:
            self._projects, self._conflicts = discover_projects(self.paths.root)

    @property
    def projects(self):
        self._scan()

        return self._projects

    @property
    def conflicts(self):
        self._scan()

        return self._conflicts

    def get_project_dir(self, proj_name):
        if proj_name in self.conflicts:
            raise AmbiguousProjectName("%s is claimed by more than one project in %s: %s" % \
                                       (proj_name, self.paths.root, ', '.join(self.conflicts[proj_name])))

        return self.projects.get(proj_name)

_project_indexes = dict()

def get_project_index(root=None):
    # one scan per workspace per run: builders are created repeatedly while a
    # project compiles
    paths = root if isinstance(root, WorkspacePaths) else WorkspacePaths(root)

    try:
        return _project_indexes[paths.root]

    except KeyError:
        index = ProjectIndex(paths)
        _project_indexes[paths.root] = index

        return index

def invalidate_project_index(root=None):
    paths = root if isinstance(root, WorkspacePaths) else WorkspacePaths(root)

    try:
        del _project_indexes[paths.root]

    except KeyError:
        pass

def get_project_builder(proj_name=None, target=None, build_loader=False, root=None, **kwargs):
    paths = root if isinstance(root, WorkspacePaths) else WorkspacePaths(root)
    index = get_project_index(paths)

    if not proj_name:
        raise ProjectNotFoundException("no project name given")

    project_dir = index.get_project_dir(proj_name)

    if project_dir is not None:
        try:
            return get_builder(project_dir, target, build_loader=build_loader, root=paths, **kwargs)

        except KeyError:
            pass # not a buildable project: try a build configuration below

    # try to build from config
    configs = get_build_configs(paths)

    if proj_name not in configs:
        raise ProjectNotFoundException(project_not_found_message(proj_name, paths, index))

    # build from config
    return ConfigBuilder(build_config=configs[proj_name], board_type=target, root=paths, **kwargs)

def project_not_found_message(proj_name, paths, index):
    message = "Project %s not found in workspace: %s" % (proj_name, paths.root)

    suggestions = sorted([name for name in index.projects if proj_name.lower() in name.lower()])

    if suggestions:
        message += " (did you mean: %s?)" % (', '.join(suggestions))

    return message


# make a new project in the current working dir
def make_project(proj_name):
    logging.info("Creating new project: %s" % (proj_name))

    # create new firmware ID
    fwid = str(uuid.uuid4())

    # set project dir name
    project_dir = proj_name

    # create project dir
    os.mkdir(project_dir)

    # get path to project template
    template_dir = os.path.join(SETTINGS_DIR, 'project_template')

    # copy project template
    for f in os.listdir(template_dir):
        shutil.copy(os.path.join(template_dir, f), project_dir)

    # open settings file
    with open(os.path.join(project_dir, SETTINGS_FILE), 'r+') as f:
        s = f.read()

        # replace template strings
        s = s.replace(PROJECT_NAME_PLACEHOLDER, proj_name)
        s = s.replace('%(FWID)', fwid)

        f.truncate(0)
        f.seek(0)
        f.write(s)

    logging.info("New project: '%s' created with firmware ID: %s" % (proj_name, fwid))

    # the new project is part of this workspace now
    invalidate_project_index()

def get_fwid():
    logging.info("Creating FWID")

    return str(uuid.uuid4())


def main():
    log_format = '%(log_color)s%(levelname)s %(blue)s%(asctime)s.%(msecs)03d %(white)s%(message)s'
    util.setup_basic_logging(level=logging.INFO, log_format=log_format)

    parser = argparse.ArgumentParser(description='SapphireMake')

    parser.add_argument("--clean", "-c", action="store_true", help="clean only")
    parser.add_argument("--project", "-p", action="append", help="projects to build")
    parser.add_argument("--build_all", action="store_true", help="build all config projects")
    parser.add_argument("--target", "-t", action="store", help="set build target")
    parser.add_argument("--def", "-D", action="append", help="pass define to compiler")
    parser.add_argument("--dir", "-d", action="append", help="directories to build")
    parser.add_argument("--loader",action="store_true", help="build bootloader")
    parser.add_argument("--list", "-l", action="store_true", help="list projects in this workspace")
    parser.add_argument("--list_configs", action="store_true", help="list build configurations")
    parser.add_argument("--create", help="create a new template project")
    parser.add_argument("--fwid", action="store_true", help="create a firmware ID")
    parser.add_argument("--make_release", action="store_true", help="make current build a release package")
    parser.add_argument("--install_build_tools", action="store_true", help="install build tools")
    parser.add_argument("--load_esp32", action="store_true", help="Load to ESP32")
    parser.add_argument("--load_esp32_loader", action="store_true", help="Load bootloader to ESP32")
    parser.add_argument("--load_esp32s3", action="store_true", help="Load to ESP32-S3")
    parser.add_argument("--load_esp32s3_loader", action="store_true", help="Load bootloader to ESP32-S3")
    parser.add_argument("--monitor", action="store_true", help="Run serial monitor")
    parser.add_argument("--reconnect", action="store_true", help="Auto reconnect serial monitor")
    parser.add_argument("--port", action="store", default=None, help="Set serial port")
    parser.add_argument("--force_single_core", action="store_true", default=False, help="Force single core on ESP32")

    args = vars(parser.parse_args())

    logging.info("SapphireMake")

    # the workspace root is the top level folder of the project tree: it holds
    # targets/, configurations/ and the build scripts. it is resolved once here
    # and carried by every builder created below.
    paths = WorkspacePaths(os.getcwd())

    # set target dir to cwd
    target_dir = paths.root

    logging.info("Target dir: %s" % (target_dir))
    logging.info("Workspace root: %s" % (paths.root))

    settings.set_app_dir(paths.root)

    # make sure the data dir exists
    try:
        os.makedirs(DATA_DIR)

    except OSError:
        pass

    logging.info("Data dir: %s" % (DATA_DIR))


    # check if making a release
    if args["make_release"]:
        
        # get current packages
        releases = firmware_package.get_releases()

        release_name = input("Enter release name: ")

        # check if we already have this release
        if release_name in releases:
            print("This release already exists.")

            overwrite = input("Enter 'overwrite' to overwrite this release: ")

            if overwrite != 'overwrite':
                print("Release cancelled")
                return

            # erase original release
            shutil.rmtree(firmware_package.firmware_package_dir(release=release_name), True)

        # copy build package to new name
        shutil.copytree(get_build_package_dir(), firmware_package.firmware_package_dir(release=release_name))

        shutil.make_archive(firmware_package.firmware_package_dir(release=release_name), 'zip', firmware_package.firmware_package_dir(release=release_name))

        # erase build release
        shutil.rmtree(get_build_package_dir(), True)

        return

    # check if installing build tools
    if args["install_build_tools"]:
        get_tools()
        return

    # check if listing
    if args["list"]:
        index = get_project_index(paths)

        print("Workspace: %s" % (paths.root))

        for name in sorted(index.projects):
            print("%20s %s" % (name, os.path.relpath(index.projects[name], paths.root)))

        for name in sorted(index.conflicts):
            print("%20s AMBIGUOUS (%s)" % (name, ', '.join([os.path.relpath(p, paths.root) for p in index.conflicts[name]])))

        return

    if args["list_configs"]:
        pprint(get_build_configs(paths))
        return

    if args["fwid"]:
        print(get_fwid())
        return

    # check if creating a new project
    if args["create"]:
        make_project(args["create"])
        return

    # check if loading to an ESP32
    if args["load_esp32"]:
        # check if project is given
        if not args["project"]:
            print("Must specify project to load!")
            return

        proj = args["project"][0]

        try:
            package = get_firmware_package(proj)
        except FirmwarePackageNotFound:
            print(f"Could not find package for {proj}")

            return

        # redirect stdout to buffer so we can capture esptool output
        from io import StringIO
        old_stdout = sys.stdout
        temp_stdout = StringIO()
        sys.stdout = temp_stdout

        # get chip info
        esptool_cmd = f'--chip esp32 --baud 2000000 chip_id'
        if args['port'] is not None:
            esptool_cmd = f'--port {args["port"]} ' + esptool_cmd

        esptool.main(esptool_cmd.split())

        # restore stdout
        sys.stdout = old_stdout

        chip_info = temp_stdout.getvalue()

        # check if single or dual core chip
        single_core = False
        if chip_info.find('Single Core') >= 0 or args['force_single_core']:
            single_core = True

        target = 'esp32'
        if single_core:
            target = 'esp32_single'

            print("ESP32 single core")

        else:
            print("ESP32 dual core")

        # extract firmware image and write to file
        image = package.images[target]['firmware.bin']
        temp_filename = '__temp_firmware.bin'
        with open(temp_filename, 'wb') as f:
            f.write(image)

        esptool_cmd = f'--chip esp32 --baud 2000000 write_flash 0x10000 {temp_filename}'

        if args['port'] is not None:
            esptool_cmd = f'--port {args["port"]} ' + esptool_cmd

        esptool.main(esptool_cmd.split())

        # remove temp file
        try:
            os.remove(temp_filename)

        except FileNotFoundError:
            pass
        
        if not args["monitor"]:
            return

    elif args["load_esp32_loader"]:
        proj = 'loader_esp32'

        builder = get_project_builder(proj, build_loader=True, target='esp32_loader', root=paths)

        os.chdir(builder.target_dir)

        esptool.main(f'--chip esp32 --baud 2000000 write_flash 0x8000 partition-table.espbin'.split())
        esptool.main(f'--chip esp32 --baud 2000000 write_flash 0x1000 main.bin'.split())

        if not args["monitor"]:
            return

    elif args["load_esp32s3"]:
        # check if project is given
        if not args["project"]:
            print("Must specify project to load!")
            return

        proj = args["project"][0]

        try:
            package = get_firmware_package(proj)
        except FirmwarePackageNotFound:
            print(f"Could not find package for {proj}")

            return

        # extract firmware image and write to file
        image = package.images['esp32_s3']['firmware.bin']
        temp_filename = '__temp_firmware.bin'
        with open(temp_filename, 'wb') as f:
            f.write(image)

        esptool_cmd = f'--chip esp32s3 --baud 2000000 write_flash 0x10000 {temp_filename}'

        if args['port'] is not None:
            esptool_cmd = f'--port {args["port"]} ' + esptool_cmd

        esptool.main(esptool_cmd.split())

        # remove temp file
        try:
            os.remove(temp_filename)

        except FileNotFoundError:
            pass

        if not args["monitor"]:
            return

    elif args["load_esp32s3_loader"]:
        proj = 'loader_esp32_s3'

        builder = get_project_builder(proj, build_loader=True, target='esp32_s3_loader', root=paths)

        os.chdir(builder.target_dir)

        # ESP32-S3 ROM loads the second stage from 0x0 (classic ESP32: 0x1000)
        esptool.main(f'--chip esp32s3 --baud 2000000 write_flash 0x8000 partition-table.espbin'.split())
        esptool.main(f'--chip esp32s3 --baud 2000000 write_flash 0x0 main.bin'.split())

        if not args["monitor"]:
            return

    if args["monitor"]:
        serial_monitor.monitor(portname=args['port'], reconnect=args['reconnect'])
        return

    # check if setting target
    if args["target"]:
        board_type = args["target"]

    else:
        board_type = "chromatron_classic"

    if args["loader"]:
        build_loader = True

    else:
        build_loader = False


    if args["build_all"]:
        configs = get_build_configs(paths)
        
        args["project"] = list(configs.keys())

    if args['def']:
        defines = args['def']
    else:
        defines = []

    # check if project is given
    if args["project"]:
        for p in args["project"]:
            logging.info("Project: %s" % (p))

            try:
                builder = get_project_builder(p, build_loader=build_loader, target=board_type, defines=defines, root=paths)
            except Exception:
                raise

            # init logging
            builder.init_logging()

            # run clean
            if args["clean"]:
                builder.clean()

            else:
                try:
                    builder.build()

                except BuildFailedException as e:
                    logging.error("%s" % (e))
                    sys.exit(1)

    # check if directory is given
    elif args["dir"]:
        for d in args["dir"]:
            target_dir = os.path.abspath(d)

            builder = get_builder(target_dir, board_type, build_loader=build_loader, defines=defines, root=paths)

            # init logging
            builder.init_logging()

            # run clean
            builder.clean()

            if not args["clean"]:
                builder.build()

    # build in current directory
    else:
        builder = get_builder(target_dir, board_type, build_loader=build_loader, defines=defines, root=paths)

        # init logging
        builder.init_logging()

        # run clean
        builder.clean()

        if not args["clean"]:
            builder.build()



if __name__ == "__main__":
    main()
    
