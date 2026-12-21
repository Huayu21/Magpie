"""Slim catalog/resource/source contracts only; does not compile or run Magpie."""
import json
from pathlib import Path
import re
import unittest
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]

FRAME_IDS = [
    r'DLSSFG\DLSS_FrameGeneration',
    r'XeSSFG\XeSS_FrameGeneration',
    r'FSR3FG\FSR3_FrameGeneration',
    r'FrayxelFG\Frayxel_FrameGeneration',
    r'NvidiaVFX\VFG',
]
UPSCALE_IDS = ['Bicubic', 'Bilinear', 'Lanczos', 'Nearest', r'NvidiaVFX\Upscale']


def read(path):
    return (ROOT / path).read_text(encoding='utf-8-sig')


def literal_ids(text):
    return [value.replace('\\\\', '\\') for value in re.findall(r'"([^"\n]+)"', text)]


class EffectDescriptionContracts(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.catalogs = {lang: json.loads(read(f'src/Magpie/EffectCatalog/{lang}.json'))
                        for lang in ('zh-Hans', 'en-US')}
        cls.effects = {lang: {e['id']: e for e in catalog['effects']}
                       for lang, catalog in cls.catalogs.items()}
        cls.resources = {}
        for lang in cls.catalogs:
            nodes = ET.fromstring(read(f'src/Magpie/Resources.language-{lang}.resw')).findall('data')
            cls.resources[lang] = {n.attrib['name']: n.findtext('value') for n in nodes}
            if len(nodes) != len(cls.resources[lang]):
                raise AssertionError(f'Duplicate resource key: {lang}')

    def test_catalog_structure_and_modules(self):
        for lang, catalog in self.catalogs.items():
            ids = [c['id'] for c in catalog['categories']]
            self.assertEqual(ids, ['frame', 'upscale', 'antialiasing', 'sharpen'], lang)
            self.assertEqual(len(catalog['effects']), 10, lang)
            effects = self.effects[lang]
            self.assertEqual([e['id'] for e in catalog['effects'] if e['category'] == 'frame'], FRAME_IDS)
            self.assertEqual([e['id'] for e in catalog['effects'] if e['category'] == 'upscale'], UPSCALE_IDS)
            for entry in catalog['effects']:
                self.assertIn(entry['category'], ('frame', 'upscale'), (lang, entry['id']))
                self.assertEqual(entry['subcategory'], '', (lang, entry['id']))
                self.assertEqual(entry['purposes'], [entry['category']], (lang, entry['id']))
                self.assertIn(entry['level'], ('first_try', 'advanced'), (lang, entry['id']))
                self.assertNotIn('\n', entry['summary'], (lang, entry['id']))
        for entry in self.catalogs['en-US']['effects']:
            self.assertIsNone(re.search(r'[\u4e00-\u9fff]', entry['summary'] + entry['details']), entry['id'])
        hdr = json.loads(read('src/Magpie/EffectCatalog/hdr-components.json'))
        self.assertEqual(hdr, {'category': None, 'effects': []})

    def test_advanced_shortcut_points_to_installed_entries(self):
        block = read('src/Magpie/EffectPickerModel.h').split('ADVANCED_PICKER_EFFECTS[] = {', 1)[1].split('};', 1)[0]
        ids = literal_ids(block)
        self.assertEqual(len(ids), len(set(ids)))
        self.assertLessEqual(set(ids), set(self.effects['en-US']))
        expected_advanced = {e['id'] for e in self.catalogs['en-US']['effects'] if e['level'] == 'advanced'}
        self.assertEqual(set(ids), expected_advanced)

    def test_current_names_and_legacy_search_aliases(self):
        def normalize(text):
            return re.sub(r'[_\\/\-\s]', '', text).lower()
        for lang, effects in self.effects.items():
            for id, e in effects.items():
                searchable = normalize(e['search'])
                self.assertIn(normalize(id), searchable, (lang, id))
                self.assertIn(normalize(e['name']), searchable, (lang, id))
                self.assertIn(normalize(e['summary']), searchable, (lang, id))
            fsr = effects[r'FSR3FG\FSR3_FrameGeneration']['search']
            for alias in ('FSR3FG', 'FSR 3 FG', 'FSR3_FrameGeneration'):
                self.assertIn(alias, fsr)
            frayxel = effects[r'FrayxelFG\Frayxel_FrameGeneration']['search']
            for alias in ('Frayxel FG', 'FrayxelFG', 'frayxel_gpu.dll'):
                self.assertIn(alias, frayxel)
            self.assertIn('Nvidia VFX VFG', effects[r'NvidiaVFX\VFG']['search'])
            self.assertIn('Nvidia VFX Upscale', effects[r'NvidiaVFX\Upscale']['search'])

    def test_parameter_help_is_bilingual_and_reachable(self):
        flow = ['opticalFlowMethod', 'amdOpticalFlowMode', 'nvidiaOpticalFlowQuality']
        parameters = {
            r'DLSSFG\DLSS_FrameGeneration': ['multiplier'] + flow,
            r'XeSSFG\XeSS_FrameGeneration': ['multiplier'] + flow,
            r'FSR3FG\FSR3_FrameGeneration': flow,
            r'FrayxelFG\Frayxel_FrameGeneration': ['multiplier', 'shaderVariant'],
            r'NvidiaVFX\VFG': ['model', 'multiplier', 'automaticShotDetection'],
            r'NvidiaVFX\Upscale': ['sharpness'],
        }
        for effect, params in parameters.items():
            shader = read('src/Effects/' + effect.replace('\\', '/') + '.hlsl')
            for param in params:
                self.assertRegex(shader, r'\b(?:int|float) ' + param + ';')
                key = 'EffectParam_' + re.sub(r'[^A-Za-z0-9]', '_', effect) + '_' + param + '_Description'
                for lang, resources in self.resources.items():
                    self.assertTrue(resources.get(key), (lang, key))
        for lang, resources in self.resources.items():
            for key in ('EffectPicker_CustomSummary', 'EffectPicker_CustomDetails',
                        'EffectPicker_CustomCategoryDescription', 'NvidiaVfx_Upscale_AutoHelp',
                        'NvidiaVfx_Upscale_FixedHelp'):
                self.assertTrue(resources.get(key), (lang, key))
        # Both parameter surfaces must still use the common localized helper.
        for path in ('src/Magpie/EffectParametersViewModel.cpp', 'src/Magpie.Core/OverlayDrawer.cpp'):
            self.assertIn('EffectParameterLocalization::Tooltip', read(path))

    def test_essential_conditions_and_moved_parameter_help(self):
        for lang, effects in self.effects.items():
            fsr = effects[r'FSR3FG\FSR3_FrameGeneration']
            self.assertRegex(fsr['summary'], r'2[×x]')
            self.assertIn('SDR', fsr['summary'])
            self.assertIn('x64', fsr['details'])
            self.assertRegex(fsr['details'], r'实验性|Experimental')
            frayxel = effects[r'FrayxelFG\Frayxel_FrameGeneration']
            self.assertRegex(frayxel['summary'], r'实验性|experimental')
            for token in ('D3D11', 'frayxel_gpu.dll'):
                self.assertIn(token, frayxel['details'])
            vfg = effects[r'NvidiaVFX\VFG']
            for token in ('SDR', 'Ada', 'Blackwell', 'x64'):
                self.assertIn(token, vfg['details'])
            help = self.resources[lang]['EffectParam_DLSSNR_DLSSNR_AI_Filter_residualMultiplier_Description']
            self.assertRegex(help, r'全部处理层|all passes')
            for effect, param in ((r'FSR3FG\FSR3_FrameGeneration', 'opticalFlowMethod'),
                                  (r'DLSSFG\DLSS_FrameGeneration', 'opticalFlowMethod'),
                                  (r'XeSSFG\XeSS_FrameGeneration', 'opticalFlowMethod')):
                key = 'EffectParam_' + re.sub(r'[^A-Za-z0-9]', '_', effect) + '_' + param + '_Description'
                self.assertRegex(self.resources[lang][key], r'重新启动缩放|Restart scaling')


if __name__ == '__main__':
    unittest.main(verbosity=2)
