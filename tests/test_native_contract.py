"""Check helper versions and panel contract fields without rewriting sources."""
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
from unittest import mock


ROOT = Path(__file__).resolve().parents[1]
module_spec = importlib.util.spec_from_file_location(
    'generate_native_contract', ROOT / 'tools/generate_native_contract.py')
generator = importlib.util.module_from_spec(module_spec)
module_spec.loader.exec_module(generator)


class NativeContractVersions(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory(prefix='am-native-contract-')
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        (self.root / 'resources').mkdir()
        self.contract = json.loads((ROOT / 'resources/native-contract.json').read_text(encoding='utf-8'))
        self.patch = mock.patch.object(generator, 'ROOT', self.root)
        self.patch.start()
        self.addCleanup(self.patch.stop)

    def write_versions(self, package='0.10.25', helper='0.10.21', cmake=None):
        self.contract['version'] = helper
        (self.root / 'resources/native-contract.json').write_text(
            json.dumps(self.contract), encoding='utf-8')
        (self.root / 'SoundPrep.lua').write_text(
            '' if package is None else f'-- @version {package}\n', encoding='utf-8')
        (self.root / 'CMakeLists.txt').write_text(
            f'project(AuditionMacro VERSION {helper if cmake is None else cmake} LANGUAGES C CXX)\n',
            encoding='utf-8')

    def test_lua_only_release_preserves_generated_helper_contracts(self):
        self.write_versions(package='0.10.21')
        before = generator.outputs()
        self.write_versions(package='0.10.25')
        self.assertEqual(generator.outputs(), before)
        self.assertIn('"version":"0.10.21"', before['native/contract.h'])

    def test_package_release_order_is_numeric(self):
        for package, helper in (('0.10.10', '0.10.9'), ('0.11.0', '0.10.99'), ('1.0.0', '0.99.99')):
            with self.subTest(package=package, helper=helper):
                self.write_versions(package=package, helper=helper)
                self.assertEqual(len(generator.outputs()), 2)

    def test_package_cannot_predate_bundled_helper(self):
        for package, helper in (('0.10.20', '0.10.21'), ('0.10.9', '0.10.10'), ('0.9.99', '0.10.0')):
            with self.subTest(package=package, helper=helper):
                self.write_versions(package=package, helper=helper)
                with self.assertRaisesRegex(SystemExit, 'package version is older'):
                    generator.outputs()

    def test_cmake_still_matches_helper_not_package(self):
        self.write_versions(cmake='0.10.25')
        with self.assertRaisesRegex(SystemExit, 'CMakeLists.txt version does not match'):
            generator.outputs()

    def test_malformed_or_missing_package_version_is_rejected(self):
        for value in (None, '', 'v0.10.25', '0.10', '0.10.25.1', '0.10.025', '0.10.25 extra', '0.10.25-beta1'):
            with self.subTest(version=value):
                self.write_versions(package=value)
                with self.assertRaisesRegex(SystemExit, r'SoundPrep.lua version must be'):
                    generator.outputs()

    def test_malformed_helper_and_cmake_versions_are_rejected(self):
        for source in ('helper', 'cmake'):
            for value in ('0.10', 'v0.10.21', '0.10.021'):
                with self.subTest(source=source, version=value):
                    self.write_versions(**{source: value})
                    with self.assertRaisesRegex(SystemExit, 'version must be'):
                        generator.outputs()


class NativePanelContract(unittest.TestCase):
    def test_manager_fields_match_native_fixture(self):
        bar = json.loads((ROOT / 'resources/native-contract.json').read_text(encoding='utf-8'))['bar']
        state = json.loads((ROOT / 'tests/native-manager-state.json').read_text(encoding='utf-8'))
        self.assertIn({'name': 'manager', 'type': 'object', 'required': False}, bar['fields'])
        types = {bool: 'boolean', int: 'number', str: 'string', list: 'array'}

        def fields(obj):
            return [{'name': name, 'type': types[type(value)], 'required': True}
                    for name, value in obj.items()]

        self.assertCountEqual(bar['manager_fields'], fields(state))
        for item in state['items']:
            self.assertCountEqual(bar['manager_item_fields'], fields(item))

    def test_value_fields_match_native_fixtures(self):
        contract = json.loads((ROOT / 'resources/native-contract.json').read_text(encoding='utf-8'))
        types = {bool: 'boolean', int: 'number', float: 'number', str: 'string'}
        for panel in ('settings', 'editor'):
            with self.subTest(panel=panel):
                state = json.loads((ROOT / f'tests/native-{panel}-state.json').read_text(encoding='utf-8'))
                self.assertCountEqual(
                    [(field['name'], field['type'], field['required'])
                     for field in contract['bar'][f'{panel}_value_fields']],
                    [(name, types[type(value)], True) for name, value in state['values'].items()],
                )


if __name__ == '__main__':
    unittest.main()
